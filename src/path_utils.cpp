#include "path_utils.h"
#include <filesystem>
#include <cstdlib>
#include <limits>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace fs = std::filesystem;

std::string get_executable_path() {
    char path[PATH_MAX];
#ifdef __APPLE__
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) != 0) {
        return "";
    }
    return std::string(path);
#elif defined(__linux__)
    ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (len == -1) return "";
    path[len] = '\0';
    return std::string(path);
#else
    return "";
#endif
}

std::string get_executable_dir() {
    std::string exe = get_executable_path();
    if (exe.empty()) return "";
    fs::path p(exe);
    return p.parent_path().string();
}

std::string resolve_path(const std::string& path) {
    if (path.empty()) return path;

    fs::path p(path);
    if (p.is_absolute()) {
        return path;
    }

    // Try relative to current working directory
    if (fs::exists(p)) {
        return fs::absolute(p).string();
    }

    // Try relative to executable directory
    std::string exe_dir = get_executable_dir();
    if (!exe_dir.empty()) {
        fs::path near_exe = fs::path(exe_dir) / p;
        if (fs::exists(near_exe)) {
            return fs::absolute(near_exe).string();
        }
    }

    return path;
}
