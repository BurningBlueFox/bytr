module;

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

export module bytr.files;
import bytr.model;

namespace bytr::files {
namespace fs = std::filesystem;
using std::runtime_error, std::uint64_t;

// The cache must stamp the same file as the loader, even when launched via
// a symlink. Windows links the backend directly into the executable.
export fs::path backendPath() {
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    auto n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (!n || n >= path.size()) throw runtime_error("Cannot locate executable");
    path.resize(n);
    return path;
#elif defined(BYTR_MODULE)
    return BYTR_MODULE;
#else
#ifdef __APPLE__
    std::uint32_t n = 0;
    _NSGetExecutablePath(nullptr, &n);
    string path(n, '\0');
    if (_NSGetExecutablePath(path.data(), &n)) throw runtime_error("Cannot locate executable");
    auto bin = fs::canonical(path.c_str()).parent_path();
#else
    auto bin = fs::canonical("/proc/self/exe").parent_path();
#endif
    auto sibling = bin / BYTR_PLUGIN;
    if (fs::is_regular_file(sibling)) return sibling; // Build tree
    return (bin / BYTR_PLUGIN_DIR / BYTR_PLUGIN).lexically_normal();
#endif
}

#ifdef _WIN32
// All cached paths and source coordinates use UTF-8. Only native file calls
// use wide strings. Let readers continue using the old file after a rename.
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {}
    Handle(const Handle&) = delete;
    ~Handle() { if (valid()) CloseHandle(value); }
    bool valid() const { return value && value != INVALID_HANDLE_VALUE; }
};
constexpr DWORD shareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

// Cache data contains source paths and compiler flags. Keep new directories
// private even when BYTR_CACHE_DIR points into a shared parent.
void privateDirectory(const fs::path& dir) {
    Handle token(nullptr);
    DWORD size = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.value))
        throw runtime_error("Cannot identify the current user");
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &size);
    vector<BYTE> user(size);
    if (!GetTokenInformation(token.value, TokenUser, user.data(), size, &size))
        throw runtime_error("Cannot read the current user");
    auto sid = reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;
    LPWSTR id = nullptr;
    if (!ConvertSidToStringSidW(sid, &id)) throw runtime_error("Cannot read the current SID");
    std::wstring sddl = L"O:" + std::wstring(id) + L"D:P(A;OICI;FA;;;" + id + L")(A;OICI;FA;;;SY)";
    LocalFree(id);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr))
        throw runtime_error("Cannot create cache permissions");
    SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
    bool created = CreateDirectoryW(dir.c_str(), &sa);
    auto error = GetLastError();
    LocalFree(sd);
    if (!created && error != ERROR_ALREADY_EXISTS) throw runtime_error("Cannot create " + pathText(dir));

    Handle folder(CreateFileW(dir.c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES, shareAll, nullptr,
                              OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    PSID owner = nullptr;
    PACL acl = nullptr;
    if (!folder.valid() || !GetFileInformationByHandle(folder.value, &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        GetSecurityInfo(folder.value, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                        &owner, nullptr, &acl, nullptr, &sd) != ERROR_SUCCESS)
        throw runtime_error("Cannot verify cache directory " + pathText(dir));
    bool safe = owner && EqualSid(owner, sid) && acl;
    for (DWORD i = 0; safe && i < acl->AceCount; ++i) {
        void* data = nullptr;
        if (!GetAce(acl, i, &data)) { safe = false; break; }
        auto* ace = static_cast<ACCESS_ALLOWED_ACE*>(data);
        if (ace->Header.AceType == ACCESS_DENIED_ACE_TYPE) continue;
        auto* granted = &ace->SidStart;
        safe = ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
               (EqualSid(granted, sid) || IsWellKnownSid(granted, WinLocalSystemSid) ||
                IsWellKnownSid(granted, WinBuiltinAdministratorsSid));
    }
    LocalFree(sd);
    if (!safe) throw runtime_error("Expected a private cache directory: " + pathText(dir));
}
#else
void privateDirectory(const fs::path& dir) {
    if (::mkdir(dir.c_str(), 0700) && errno != EEXIST) throw runtime_error("Cannot create " + pathText(dir));
    struct stat st{};
    if (::lstat(dir.c_str(), &st) || !S_ISDIR(st.st_mode) || st.st_uid != ::geteuid() || (st.st_mode & 0077))
        throw runtime_error("Expected a private directory (0700): " + pathText(dir));
}
#endif

export string cacheDir() {
    auto get = [](const char* name) {
        const char* value = std::getenv(name);
        return value ? nativePath(value) : fs::path{};
    };
    auto dir = get("BYTR_CACHE_DIR");
    if (dir.empty()) {
#ifdef _WIN32
        dir = get("LOCALAPPDATA");
#else
        dir = get("XDG_CACHE_HOME");
        if (dir.empty()) {
#ifdef __APPLE__
            dir = get("HOME") / "Library/Caches";
#else
            dir = get("HOME") / ".cache";
#endif
        }
#endif
        dir /= "bytr";
    }
    if (!dir.is_absolute()) throw runtime_error("Set BYTR_CACHE_DIR to an absolute private directory");
    fs::create_directories(dir.parent_path());
    privateDirectory(dir);
    return pathText(dir);
}

export struct Mapping {
    string_view data;
    Mapping() = default;
    Mapping(const Mapping&) = delete;
    ~Mapping() { close(); }
    void close() {
        if (data.empty()) return;
#ifdef _WIN32
        UnmapViewOfFile(data.data());
#else
        ::munmap(const_cast<char*>(data.data()), data.size());
#endif
        data = {};
    }
    bool open(const string& name);
};

#ifdef _WIN32
bool Mapping::open(const string& name) {
    Handle file(CreateFileW(nativePath(name).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!file.valid() || !GetFileInformationByHandle(file.value, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) return false;
    auto length = uint64_t(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
    if (!length || length > SIZE_MAX) return false;
    Handle mapping(CreateFileMappingW(file.value, nullptr, PAGE_READONLY, 0, 0, nullptr));
    if (!mapping.valid()) return false;
    auto ptr = MapViewOfFile(mapping.value, FILE_MAP_READ, 0, 0, 0);
    if (!ptr) return false;
    data = {static_cast<const char*>(ptr), size_t(length)};
    return true;
}
#else
bool Mapping::open(const string& name) {
    int fd = ::open(name.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st{};
    bool ok = !::fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
    void* ptr = ok ? ::mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    ::close(fd);
    if (ptr == MAP_FAILED) return false;
    data = {static_cast<const char*>(ptr), size_t(st.st_size)};
    return true;
}
#endif

// Compare start and change times in native file-clock units. Change time
// catches metadata edits even if the original modification time is restored.
export struct Stamp {
    uint64_t device, inode, bytes, modified, changed;
    bool operator==(const Stamp&) const = default;
};
#ifdef _WIN32
export uint64_t now() {
    FILETIME t;
    GetSystemTimePreciseAsFileTime(&t);
    return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime;
}
export std::optional<Stamp> stamp(const fs::path& path) {
    Handle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, shareAll, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO times{};
    if (!file.valid() || !GetFileInformationByHandle(file.value, &info) ||
        !GetFileInformationByHandleEx(file.value, FileBasicInfo, &times, sizeof(times))) return {};
    return Stamp{info.dwVolumeSerialNumber, uint64_t(info.nFileIndexHigh) << 32 | info.nFileIndexLow,
                 uint64_t(info.nFileSizeHigh) << 32 | info.nFileSizeLow,
                 uint64_t(times.LastWriteTime.QuadPart), uint64_t(times.ChangeTime.QuadPart)};
}
#else
uint64_t nanos(timespec t) { return uint64_t(t.tv_sec) * 1000000000 + t.tv_nsec; }
export uint64_t now() {
    timespec t{};
    ::clock_gettime(CLOCK_REALTIME, &t);
    return nanos(t);
}
export std::optional<Stamp> stamp(const fs::path& path) {
    struct stat s{};
    if (::stat(path.c_str(), &s)) return {};
#ifdef __APPLE__
    auto m = s.st_mtimespec, c = s.st_ctimespec;
#else
    auto m = s.st_mtim, c = s.st_ctim;
#endif
    return Stamp{uint64_t(s.st_dev), uint64_t(s.st_ino), uint64_t(s.st_size), nanos(m), nanos(c)};
}
#endif

// Stage in the destination directory. Only source edits carry a file mode
// and need a durable write. Cache files can always be regenerated.
fs::path stage(const fs::path& path, string_view bytes, std::optional<unsigned> mode = {}) {
#ifdef _WIN32
    fs::path temp;
    HANDLE fd = INVALID_HANDLE_VALUE;
    for (unsigned i = 0; i < 128; ++i) {
        temp = path;
        temp += L".bytr." + std::to_wstring(now()) + L"." + std::to_wstring(GetCurrentProcessId());
        fd = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (fd != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
    }
    if (fd == INVALID_HANDLE_VALUE) throw runtime_error("Cannot stage " + pathText(path));
    while (!bytes.empty()) {
        DWORD n = 0, count = DWORD(std::min<size_t>(bytes.size(), 1024 * 1024));
        if (!WriteFile(fd, bytes.data(), count, &n, nullptr) || !n) break;
        bytes.remove_prefix(n);
    }
    bool ok = bytes.empty() && (!mode || FlushFileBuffers(fd));
    if (!CloseHandle(fd) || !ok) {
        DeleteFileW(temp.c_str());
        throw runtime_error("Cannot stage " + pathText(path));
    }
#else
    string temp = path.string() + ".bytr.XXXXXX";
    int fd = ::mkstemp(temp.data());
    if (fd < 0) throw runtime_error("Cannot stage " + pathText(path));
    while (!bytes.empty()) {
        auto n = ::write(fd, bytes.data(), bytes.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        bytes.remove_prefix(size_t(n));
    }
    bool ok = bytes.empty() && (!mode || (!::fchmod(fd, *mode & 0777) && !::fsync(fd)));
    if (::close(fd) || !ok) {
        ::unlink(temp.c_str());
        throw runtime_error("Cannot stage " + pathText(path));
    }
#endif
    return temp;
}

export void publish(const string& name, string_view bytes) {
    auto path = nativePath(name);
    auto temp = stage(path, bytes);
#if defined(_WIN32) && defined(FILE_RENAME_FLAG_POSIX_SEMANTICS) && NTDDI_VERSION >= NTDDI_WIN10_RS1
    // A warm reader may still have the old index mapped. Let its handles
    // continue to reference that version while new opens see the new one.
    {
        Handle file(CreateFileW(temp.c_str(), DELETE, shareAll, nullptr, OPEN_EXISTING, 0, nullptr));
        const auto& target = path.make_preferred().native();
        auto length = target.size() * sizeof(wchar_t);
        vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + length);
        auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
        rename->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
        rename->FileNameLength = DWORD(length);
        std::memcpy(rename->FileName, target.c_str(), length);
        if (file.valid() && SetFileInformationByHandle(file.value, FileRenameInfoEx, rename, DWORD(buffer.size())))
            return;
    }
#endif
    std::error_code error;
    fs::rename(temp, path, error);
    if (error) {
        fs::remove(temp, error);
        throw runtime_error("Cannot publish " + name);
    }
}

export string readSource(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw runtime_error("Cannot read " + pathText(path));
    string text{std::istreambuf_iterator<char>(file), {}};
    if (file.bad()) throw runtime_error("Cannot read " + pathText(path));
    return text;
}

export std::optional<unsigned> writableMode(const fs::path& path) {
#ifdef _WIN32
    Handle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_DATA, shareAll, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!file.valid() || !GetFileInformationByHandle(file.value, &info) || info.nNumberOfLinks != 1 ||
        info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY))
        return {};
    // A parent junction could redirect edits outside the project.
    for (auto dir = path.parent_path(); dir != dir.root_path(); dir = dir.parent_path())
        if (GetFileAttributesW(dir.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return {};
    return info.dwFileAttributes;
#else
    struct stat st{};
    if (::lstat(path.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        !(st.st_mode & 0222) || fs::canonical(path) != path) return {};
    return st.st_mode;
#endif
}

// Prepare every replacement before publishing any. Keep each original until
// all replacements succeed, so a later failure can roll back earlier files.
export class Staged {
    fs::path path, temp, backup;
    bool installed = false;
public:
    Staged() = default;
    Staged(const Staged&) = delete;
    ~Staged() {
        std::error_code ec;
        if (!temp.empty()) fs::remove(temp, ec);
        if (!backup.empty()) fs::remove(backup, ec);
    }
    void prepare(const SourceBuffer& original, const SourceBuffer& replacement) {
        path = nativePath(original.path);
        auto mode = writableMode(path);
        if (!mode || readSource(path) != original.text)
            throw runtime_error("File changed since preview: " + original.path);
        temp = stage(path, replacement.text, mode);
    }
    void install(const SourceBuffer& original) {
        fs::path keep = temp;
        keep += ".orig";
#ifdef _WIN32
        // ReplaceFile preserves the original ACL and streams. On a partial
        // failure the original may already have moved to the backup path.
        if (fs::exists(keep) || !writableMode(path) || readSource(path) != original.text)
            throw runtime_error("File changed since preview: " + original.path);
        if (!ReplaceFileW(path.c_str(), temp.c_str(), keep.c_str(), 0, nullptr, nullptr)) {
            if (GetLastError() == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2) {
                installed = true;
                backup = std::move(keep);
            }
            throw runtime_error("Cannot replace " + original.path);
        }
        backup = std::move(keep);
#else
        if (::link(path.c_str(), keep.c_str())) throw runtime_error("Cannot back up " + original.path);
        backup = std::move(keep);
        if (readSource(backup) != original.text) throw runtime_error("File changed since preview: " + original.path);
        if (::rename(temp.c_str(), path.c_str())) throw runtime_error("Cannot replace " + original.path);
#endif
        temp.clear();
        installed = true;
#ifdef _WIN32
        if (readSource(backup) != original.text) throw runtime_error("File changed since preview: " + original.path);
#endif
    }
    string rollback() {
        if (!installed) return {};
        std::error_code error;
        fs::rename(backup, path, error);
        auto recovery = error ? pathText(backup) : string{};
        backup.clear();
        return recovery;
    }
};
} // namespace bytr::files
