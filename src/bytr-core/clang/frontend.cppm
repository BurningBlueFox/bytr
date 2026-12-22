module;
#include <clang/AST/ASTConsumer.h>
#include <clang/Basic/SourceLocation.h>
#include <memory>
#include <unordered_map>

export module bytr.frontend;
export import bytr.model;

// Private to the Clang backend. Only the Backend function table crosses
// into bytr-core, so a cached lookup can run without loading Clang.
namespace bytr::frontend {
string absolute(string_view directory, string_view file);
vector<Job> commands(const string& path, const vector<string>& mappings);

struct Invocation {
    vector<string> args;
    bool providesModule = false;
};
Invocation invocation(const Job& job, Unit& unit);

// Clang calls this factory for each translation unit.
struct ConsumerFactory {
    Unit& out;
    const string& directory;
    bool inspecting;
    std::unique_ptr<clang::ASTConsumer> newASTConsumer();
};

class RecordReader {
    clang::ASTContext& ctx;
    const string& directory;
    std::unordered_map<const clang::CXXRecordDecl*, string> ids;
public:
    RecordReader(clang::ASTContext& ctx, const string& directory) : ctx(ctx), directory(directory) {}
    Location location(clang::SourceLocation pos) const;
    string identity(const clang::CXXRecordDecl* decl);
    Record read(const clang::CXXRecordDecl* decl);
};

// Only the edit planner needs macro locations and exact declaration ranges.
vector<unsigned> macroLocations(clang::ASTContext& ctx);
Editable checkEdits(const clang::CXXRecordDecl* decl, const Record& record, const vector<unsigned>& macros);
} // namespace bytr::frontend
