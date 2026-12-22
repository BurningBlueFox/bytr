module;
#include <clang/AST/ASTConsumer.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Tooling/CompilationDatabase.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/ADT/SmallString.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

module bytr.frontend;

namespace bytr::frontend {
namespace {
using namespace clang;

// FixedCompilationDatabase substitutes a generic driver name. Preserve
// our actual clang++ path so Clang can find the toolchain's headers.
struct Database : tooling::CompilationDatabase {
    tooling::CompileCommand command;
    vector<tooling::CompileCommand> getCompileCommands(llvm::StringRef) const override { return {command}; }
};

// Return errors to the TUI without writing Clang diagnostics over its frame.
struct Diagnostics : DiagnosticConsumer {
    string error;
    void HandleDiagnostic(DiagnosticsEngine::Level level, const Diagnostic& diag) override {
        // The base consumer's counters trigger a separate summary on stderr.
        if (level < DiagnosticsEngine::Error || !error.empty()) return;
        llvm::SmallString<128> message;
        diag.FormatDiagnostic(message);
        error = message.str().str();
    }
};

Unit parse(const Job& job, const vector<SourceBuffer>* buffers, bool captureDiagnostics) {
    Unit out;
    auto command = invocation(job, out);
    Database db;
    db.command = {job.directory, job.file, std::move(command.args), ""};
    Diagnostics diagnostics;
    tooling::ClangTool tool(db, {job.file});
    if (captureDiagnostics) {
        tool.setDiagnosticConsumer(&diagnostics);
        tool.setPrintErrorMessage(false);
    }
    // An empty overlay is still an inspection. It collects edit coordinates
    // from the current files before we try their proposed replacements.
    if (buffers) for (const auto& file : *buffers) tool.mapVirtualFile(file.path, file.text);
    ConsumerFactory consumers{out, job.directory, buffers != nullptr};
    auto factory = tooling::newFrontendActionFactory(&consumers);
    if (tool.run(factory.get()) || out.target.empty() || !diagnostics.error.empty())
        throw std::runtime_error("Clang failed for " + job.config + ": " + job.file +
                                 (diagnostics.error.empty() ? "" : ": " + diagnostics.error));

    // A source overlay cannot rebuild the BMIs consumed by other units.
    if (command.providesModule)
        for (auto& edit : out.edits)
            if (edit.reason.empty()) edit.reason = "module interface requires rebuilding importers";
    return out;
}

Unit analyze(const Job& job, bool captureDiagnostics) { return parse(job, nullptr, captureDiagnostics); }
Unit inspect(const Job& job, const vector<SourceBuffer>& buffers) { return parse(job, &buffers, true); }
} // namespace

extern "C" const Backend* bytr_backend() {
    static const Backend api{commands, analyze, inspect};
    return &api;
}
} // namespace bytr::frontend
