module;
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/RecordLayout.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/Version.h>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

module bytr.frontend;

namespace bytr::frontend {
using namespace clang;

Location RecordReader::location(SourceLocation pos) const {
    auto& sm = ctx.getSourceManager();
    pos = sm.getExpansionLoc(pos);
    if (pos.isInvalid() || sm.isInSystemHeader(pos)) return {};
    auto file = sm.getFileEntryRefForID(sm.getFileID(pos));
    if (!file) return {};
    return {absolute(directory, file->getName().str()), sm.getSpellingLineNumber(pos), sm.getSpellingColumnNumber(pos)};
}

// An AST node pointer is unique only within one parse. The name and source
// location identify the same definition across translation units.
string RecordReader::identity(const CXXRecordDecl* d) {
    if (!d || !(d = d->getDefinition()) || !d->getIdentifier() || d->isLambda()) return {};
    auto [it, fresh] = ids.try_emplace(d);
    if (fresh) {
        auto def = location(d->getLocation());
        if (!def.file.empty()) it->second = d->getQualifiedNameAsString() + "@" + def.file + ":" +
            std::to_string(def.line) + ":" + std::to_string(def.column);
    }
    return it->second;
}

namespace {
// Keep the compiler's facts even when ordinary field-by-field layout is
// inappropriate. The first reason is displayed in the inspector.
string recordIssue(const CXXRecordDecl* d) {
    if (d->isDependentType()) return "unresolved template";
    if (d->isUnion()) return "union members share storage";
    if (d->getNumBases()) return "base classes";
    if (d->isPolymorphic()) return "virtual dispatch";
    if (d->hasAttr<PackedAttr>() || d->hasAttr<MaxFieldAlignmentAttr>()) return "packed record";
    return {};
}

string fieldIssue(const FieldDecl* f, const Field& field, Size end, Size recordAlign) {
    if (f->isBitField()) return "bit-fields";
    if (f->hasAttr<PackedAttr>()) return "packed member";
    if (f->hasAttr<NoUniqueAddressAttr>() || f->isAnonymousStructOrUnion()) return "potentially overlapping members";
    if (field.size < 0) return "reference or incomplete member";
    if (field.size == 0 || field.align <= 0 || field.bitOffset % 8 || field.bitOffset / 8 < end ||
        (field.bitOffset / 8) % field.align || field.align > recordAlign)
        return "overlap or unusual alignment";
    return {};
}
} // namespace

Record RecordReader::read(const CXXRecordDecl* d) {
    Record r;
    r.identity = identity(d);
    if (r.identity.empty()) return {};
    r.name = d->getQualifiedNameAsString();
    r.def = location(d->getLocation());
    r.reason = recordIssue(d);

    const ASTRecordLayout* layout = nullptr;
    if (!d->isDependentType()) {
        layout = &ctx.getASTRecordLayout(d);
        r.size = layout->getSize().getQuantity();
        r.align = layout->getAlignment().getQuantity();
    }

    Size end = 0;
    for (auto* f : d->fields()) {
        auto& field = r.fields.emplace_back();
        field.name = f->getNameAsString();
        field.def = location(f->getLocation());
        auto type = f->getType();
        field.type = type.getAsString(ctx.getPrintingPolicy());
        if (layout) field.bitOffset = layout->getFieldOffset(f->getFieldIndex());
        if (layout && f->isBitField()) {
#if CLANG_VERSION_MAJOR >= 20
            field.bitWidth = f->getBitWidthValue();
#else
            field.bitWidth = f->getBitWidthValue(ctx);
#endif
        }
        if (!type->isReferenceType() && !type->isIncompleteType() && !type->isDependentType() && !type->isVariablyModifiedType()) {
            field.size = ctx.getTypeSizeInChars(type).getQuantity();
            field.align = std::max<Size>(ctx.getTypeAlignInChars(type).getQuantity(), f->getMaxAlignment() / 8);
            field.child = identity(ctx.getBaseElementType(type)->getAsCXXRecordDecl());
        }
        if (r.reason.empty()) r.reason = fieldIssue(f, field, end, r.align);
        end = field.bitOffset / 8 + field.size;
    }
    return r;
}
} // namespace bytr::frontend
