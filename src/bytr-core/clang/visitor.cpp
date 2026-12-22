module;
#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Lex/Lexer.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>

module bytr.frontend;

namespace bytr::frontend {
namespace {
using namespace clang;

// One walk per parse. Indexing collects cursor tokens, while inspection
// collects exact source locations and uses that depend on field order.
class Visitor : public RecursiveASTVisitor<Visitor> {
    ASTContext& ctx;
    SourceManager& sm;
    Unit& out;
    RecordReader records;
    bool inspecting;
    vector<unsigned> macros;

    const CXXRecordDecl* record(QualType t) {
        if (t.isNull() || t->isDependentType()) return nullptr;
        while (t->isReferenceType() || t->isPointerType() || t->isArrayType())
            t = t->isArrayType() ? ctx.getBaseElementType(t) : t->getPointeeType();
        return t->getAsCXXRecordDecl();
    }
    void token(SourceLocation pos, const CXXRecordDecl* d, string field = {}) {
        if (inspecting) return;
        auto id = records.identity(d);
        if (id.empty() || pos.isInvalid() || pos.isMacroID()) return;
        auto loc = records.location(pos);
        if (loc.file.empty()) return;
        unsigned n = Lexer::MeasureTokenLength(pos, sm, ctx.getLangOpts());
        if (n) out.tokens.push_back({std::move(loc), n, std::move(id), std::move(field)});
    }

    void unsafeUse(QualType t) {
        if (t.isNull() || t->isDependentType()) return;
        auto id = records.identity(t.getNonReferenceType()->getAsCXXRecordDecl());
        if (!id.empty()) out.unsafeUses.push_back(std::move(id));
    }

public:
    Visitor(ASTContext& ctx, const ConsumerFactory& input)
        : ctx(ctx), sm(ctx.getSourceManager()), out(input.out), records(ctx, input.directory), inspecting(input.inspecting) {
        if (inspecting) macros = macroLocations(ctx);
    }

    bool TraverseDecl(Decl* d) {
        if (!d || d->isInvalidDecl() || (d->getLocation().isValid() && sm.isInSystemHeader(d->getLocation()))) return true;
        return RecursiveASTVisitor::TraverseDecl(d);
    }

    bool VisitCXXRecordDecl(CXXRecordDecl* d) {
        if (d->isImplicit() || !d->isThisDeclarationADefinition()) return true;
        auto r = records.read(d);
        if (r.identity.empty()) return true;
        if (inspecting) {
            out.edits.push_back(checkEdits(d, r, macros));
        } else {
            token(d->getLocation(), d);
            for (auto* f : d->fields()) {
                const auto& name = r.fields[f->getFieldIndex()].name;
                if (!name.empty()) token(f->getLocation(), d, name);
            }
        }
        out.records.push_back(std::move(r));
        return true;
    }

    // Inspect semantic initializers too, including aggregates with elided braces.
    bool shouldVisitImplicitCode() const { return inspecting; }
    bool shouldVisitTemplateInstantiations() const { return inspecting; }
    bool VisitInitListExpr(InitListExpr* e) {
        if (!inspecting || !e->isSemanticForm()) return true;
        auto* syntax = e->getSyntacticForm();
        if (syntax && !syntax->getNumInits()) return true;
        for (const auto* arg : e->inits()) {
            if (!arg || isa<ImplicitValueInitExpr, CXXDefaultInitExpr>(arg)) continue;
            unsafeUse(e->getType());
            break;
        }
        return true;
    }
    bool VisitCXXParenListInitExpr(CXXParenListInitExpr* e) {
        if (inspecting && !e->getUserSpecifiedInitExprs().empty()) unsafeUse(e->getType());
        return true;
    }
    bool VisitDecompositionDecl(DecompositionDecl* d) {
        if (inspecting) unsafeUse(d->getType());
        return true;
    }

    bool VisitMemberExpr(MemberExpr* e) {
        if (auto* f = dyn_cast<FieldDecl>(e->getMemberDecl()))
            token(e->getMemberLoc(), dyn_cast<CXXRecordDecl>(f->getParent()), f->getNameAsString());
        return true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* e) { token(e->getLocation(), record(e->getType())); return true; }
    bool VisitVarDecl(VarDecl* v) { token(v->getLocation(), record(v->getType())); return true; }
    bool VisitRecordTypeLoc(RecordTypeLoc t) { token(t.getNameLoc(), dyn_cast<CXXRecordDecl>(t.getDecl())); return true; }
    bool VisitTypedefTypeLoc(TypedefTypeLoc t) { token(t.getNameLoc(), record(t.getType())); return true; }
    bool VisitAutoTypeLoc(AutoTypeLoc t) { token(t.getNameLoc(), record(t.getType())); return true; }
};

struct Consumer : ASTConsumer {
    ConsumerFactory input;
    explicit Consumer(ConsumerFactory input) : input(input) {}

    void HandleTranslationUnit(ASTContext& ctx) override {
        if (ctx.getDiagnostics().hasErrorOccurred()) return;
        input.out.target = ctx.getTargetInfo().getTriple().str();
        Visitor(ctx, input).TraverseDecl(ctx.getTranslationUnitDecl());

        // Keep every included file as a dependency of this translation unit.
        auto& sm = ctx.getSourceManager();
        for (auto it = sm.fileinfo_begin(); it != sm.fileinfo_end(); ++it) {
            auto file = it->second->OrigEntry;
            if (file) input.out.files.push_back(absolute(input.directory, file->getName().str()));
        }
    }
};
} // namespace

std::unique_ptr<clang::ASTConsumer> ConsumerFactory::newASTConsumer() {
    return std::make_unique<Consumer>(*this);
}
} // namespace bytr::frontend
