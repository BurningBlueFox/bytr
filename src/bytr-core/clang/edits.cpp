module;
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <algorithm>
#include <string>
#include <vector>

module bytr.frontend;

namespace bytr::frontend {
using namespace clang;

vector<unsigned> macroLocations(ASTContext& ctx) {
    auto& sm = ctx.getSourceManager();
    vector<unsigned> expansions;
    // A macro can occur between two ordinary endpoints, e.g. int data[N].
    for (unsigned i = 1; i < sm.local_sloc_entry_size(); ++i) {
        const auto& entry = sm.getLocalSLocEntry(i);
        if (!entry.isExpansion()) continue;
        auto start = entry.getExpansion().getExpansionLocStart();
        if (start.isFileID()) expansions.push_back(start.getRawEncoding());
    }
    std::sort(expansions.begin(), expansions.end());
    return expansions;
}

namespace {
string fieldRanges(const CXXRecordDecl* d, const vector<unsigned>& expansions, vector<SourceRangeBytes>& ranges) {
    auto& ctx = d->getASTContext();
    auto& sm = ctx.getSourceManager();
    if (d->isFromASTFile()) return "imported declaration";
    auto sameFile = [&](SourceLocation loc) {
        return loc.isValid() && loc.isFileID() && sm.isWrittenInSameFile(d->getLocation(), loc);
    };
    if (!sameFile(d->getLocation()) || !sameFile(d->getBraceRange().getBegin()) ||
        !sameFile(d->getBraceRange().getEnd())) return "macro or split record declaration";
    if (isa<ClassTemplateSpecializationDecl>(d)) return "template specialization";
    if (d->hasUserDeclaredConstructor() || d->hasUserDeclaredDestructor())
        return "user-declared constructor or destructor";
    for (const auto* decl : d->decls())
        if (auto* tag = dyn_cast<TagDecl>(decl); tag && tag->isEmbeddedInDeclarator())
            return "type defined within a declaration";
    for (const auto* f : d->fields()) {
        if (f->isImplicit() || !f->getIdentifier()) return "implicit or unnamed field";
        if (f->getAccess() != (*d->field_begin())->getAccess()) return "mixed field access";
        if (!f->getType().isTrivialType(ctx)) return "nontrivial field type";
        if (f->hasAttrs()) return "field attributes";
        if (f->hasInClassInitializer()) {
            auto* init = f->getInClassInitializer();
            if (!init || init->isValueDependent() || init->HasSideEffects(ctx) ||
                !init->isConstantInitializer(ctx, /*ForRef=*/false))
                return "order-sensitive field initializer";
        }
        auto first = f->getBeginLoc(), last = f->getEndLoc();
        if (!sameFile(first) || !sameFile(f->getLocation()) || !sameFile(last))
            return "macro or split field declaration";
        auto after = Lexer::findLocationAfterToken(last, tok::semi, sm, ctx.getLangOpts(), false);
        if (!sameFile(after)) return "multiple declarators or missing semicolon";
        auto macro = std::lower_bound(expansions.begin(), expansions.end(), first.getRawEncoding());
        if (macro != expansions.end() && *macro < after.getRawEncoding()) return "macro in field declaration";
        unsigned begin = sm.getFileOffset(first), end = sm.getFileOffset(after);
        if (begin >= end || (!ranges.empty() && begin < ranges.back().end))
            return "overlapping declarations";
        ranges.push_back({begin, end});
    }
    return {};
}
} // namespace

Editable checkEdits(const CXXRecordDecl* decl, const Record& record, const vector<unsigned>& macros) {
    Editable edit{record.identity, record.reason, {}};
    if (edit.reason.empty()) edit.reason = fieldRanges(decl, macros, edit.fields);
    return edit;
}
} // namespace bytr::frontend
