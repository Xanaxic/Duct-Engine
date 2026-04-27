#include "engine/core/io/vfs.h"
#include "engine/core/error/result.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace duct::io;
using duct::ErrorCode;
using duct::Result;

namespace {

[[noreturn]] void FailCheck(const char* expression, const char* file, int line) {
    std::fprintf(stderr, "Check failed: %s (%s:%d)\n", expression, file, line);
    std::abort();
}

void Check(bool condition, const char* expression, const char* file, int line) {
    if (!condition) {
        FailCheck(expression, file, line);
    }
}

/// Create a temp directory for VFS tests and return its path.
auto CreateTempDir(const std::string& name) -> std::filesystem::path {
    auto dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::create_directories(dir);
    return dir;
}

/// Write a text file with the given content.
void WriteFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream << content;
}

/// Write a binary file with the given bytes.
void WriteBinaryFile(const std::filesystem::path& path, const std::vector<char>& data) {
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream.write(data.data(), static_cast<std::streamsize>(data.size()));
}

/// Remove a temp directory recursively.
void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    (void)ec;
}

} // namespace

#define DUCT_TEST_CHECK(expression) Check((expression), #expression, __FILE__, __LINE__)
#undef assert
#define assert(expression) DUCT_TEST_CHECK(expression)

// ---------------------------------------------------------------------------
// Test 1: Basic mount + ReadText of a known file
// ---------------------------------------------------------------------------
void TestBasicMountAndReadText() {
    const auto dir = CreateTempDir("duct_vfs_test_readtext");
    WriteFile(dir / "hello.txt", "Hello, VFS!");

    VFS vfs;
    auto mountResult = vfs.Mount({"/data", dir, 0});
    assert(mountResult.IsOk());

    auto readResult = vfs.ReadText("/data/hello.txt");
    assert(readResult.IsOk());
    assert(readResult.Unwrap() == "Hello, VFS!");

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 2: Exists returns true for existing, false for non-existing
// ---------------------------------------------------------------------------
void TestExists() {
    const auto dir = CreateTempDir("duct_vfs_test_exists");
    WriteFile(dir / "real.txt", "content");

    VFS vfs;
    assert(vfs.Mount({"/assets", dir, 0}).IsOk());

    assert(vfs.Exists("/assets/real.txt") == true);
    assert(vfs.Exists("/assets/nonexistent.txt") == false);
    assert(vfs.Exists("/unmounted/path.txt") == false);

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 3: ".." path traversal returns error
// ---------------------------------------------------------------------------
void TestPathTraversal() {
    const auto dir = CreateTempDir("duct_vfs_test_traversal");
    WriteFile(dir / "safe.txt", "safe");

    VFS vfs;
    assert(vfs.Mount({"/config", dir, 0}).IsOk());

    // Direct ".." traversal
    auto result1 = vfs.Resolve("/config/../secret.txt");
    assert(result1.IsErr());
    assert(result1.GetError() == ErrorCode::InvalidPath);

    // Deeper traversal
    auto result2 = vfs.Resolve("/config/foo/../../etc/passwd");
    assert(result2.IsErr());
    assert(result2.GetError() == ErrorCode::InvalidPath);

    // Traversal at root level
    auto result3 = vfs.Resolve("/../../../etc/passwd");
    assert(result3.IsErr());

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 4: Multiple mounts with different priorities
// ---------------------------------------------------------------------------
void TestPriorityOrdering() {
    const auto dirHigh = CreateTempDir("duct_vfs_test_high");
    const auto dirLow = CreateTempDir("duct_vfs_test_low");

    WriteFile(dirHigh / "shared.txt", "from_high");
    WriteFile(dirLow / "shared.txt", "from_low");
    WriteFile(dirLow / "low_only.txt", "only_in_low");

    VFS vfs;

    // Mount low priority first
    assert(vfs.Mount({"/assets", dirLow, 1}).IsOk());
    // Mount high priority second
    assert(vfs.Mount({"/assets", dirHigh, 10}).IsOk());

    // High priority mount should win for shared files
    auto readResult = vfs.ReadText("/assets/shared.txt");
    assert(readResult.IsOk());
    assert(readResult.Unwrap() == "from_high");

    // Low priority mount should still be accessible for unique files
    auto lowResult = vfs.ReadText("/assets/low_only.txt");
    assert(lowResult.IsOk());
    assert(lowResult.Unwrap() == "only_in_low");

    RemoveTempDir(dirHigh);
    RemoveTempDir(dirLow);
}

// ---------------------------------------------------------------------------
// Test 5: Resolve returns correct physical path
// ---------------------------------------------------------------------------
void TestResolve() {
    const auto dir = CreateTempDir("duct_vfs_test_resolve");
    WriteFile(dir / "test.txt", "test");

    VFS vfs;
    assert(vfs.Mount({"/config", dir, 0}).IsOk());

    auto result = vfs.Resolve("/config/test.txt");
    assert(result.IsOk());

    auto expected = std::filesystem::weakly_canonical(dir / "test.txt");
    assert(result.Unwrap() == expected);

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 6: Windows backslash input normalized (platform-conditional)
// ---------------------------------------------------------------------------
void TestBackslashNormalization() {
    const auto dir = CreateTempDir("duct_vfs_test_backslash");
    WriteFile(dir / "file.txt", "backslash content");

    VFS vfs;
    assert(vfs.Mount({"/data", dir, 0}).IsOk());

#ifdef DUCT_PLATFORM_WINDOWS
    // On Windows, backslash input should be normalized to forward slash
    auto result = vfs.ReadText("\\data\\file.txt");
    assert(result.IsOk());
    assert(result.Unwrap() == "backslash content");
#else
    // On non-Windows, backslash is a valid filename character — skip this test.
    // Instead, verify that forward-slash paths work correctly.
    auto result = vfs.ReadText("/data/file.txt");
    assert(result.IsOk());
    assert(result.Unwrap() == "backslash content");
#endif

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 7: Unmount removes the mount and file no longer resolvable
// ---------------------------------------------------------------------------
void TestUnmount() {
    const auto dir = CreateTempDir("duct_vfs_test_unmount");
    WriteFile(dir / "gone.txt", "will be gone");

    VFS vfs;
    assert(vfs.Mount({"/temp", dir, 0}).IsOk());
    assert(vfs.GetMountCount() == 1);

    // File should be accessible before unmount
    assert(vfs.Exists("/temp/gone.txt") == true);

    // Unmount
    auto unmountResult = vfs.Unmount("/temp");
    assert(unmountResult.IsOk());
    assert(vfs.GetMountCount() == 0);

    // File should no longer be resolvable
    assert(vfs.Exists("/temp/gone.txt") == false);

    // Unmounting again should return error
    auto unmountAgain = vfs.Unmount("/temp");
    assert(unmountAgain.IsErr());
    assert(unmountAgain.GetError() == ErrorCode::FileNotFound);

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 8: ReadBinary returns correct bytes
// ---------------------------------------------------------------------------
void TestReadBinary() {
    const auto dir = CreateTempDir("duct_vfs_test_binary");
    std::vector<char> rawData = {0x00, 0x01, 0x02, static_cast<char>(0xFF), static_cast<char>(0xFE)};
    WriteBinaryFile(dir / "binary.dat", rawData);

    VFS vfs;
    assert(vfs.Mount({"/assets", dir, 0}).IsOk());

    auto result = vfs.ReadBinary("/assets/binary.dat");
    assert(result.IsOk());

    const auto& bytes = result.Unwrap();
    assert(bytes.size() == rawData.size());
    for (std::size_t i = 0; i < rawData.size(); ++i) {
        assert(static_cast<unsigned char>(bytes[i]) == static_cast<unsigned char>(rawData[i]));
    }

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 9: Clear removes all mounts
// ---------------------------------------------------------------------------
void TestClear() {
    const auto dir1 = CreateTempDir("duct_vfs_test_clear1");
    const auto dir2 = CreateTempDir("duct_vfs_test_clear2");

    VFS vfs;
    assert(vfs.Mount({"/a", dir1, 0}).IsOk());
    assert(vfs.Mount({"/b", dir2, 0}).IsOk());
    assert(vfs.GetMountCount() == 2);

    vfs.Clear();
    assert(vfs.GetMountCount() == 0);

    // Neither mount should be resolvable
    assert(vfs.Exists("/a/anything") == false);
    assert(vfs.Exists("/b/anything") == false);

    RemoveTempDir(dir1);
    RemoveTempDir(dir2);
}

// ---------------------------------------------------------------------------
// Test 10: Mount with empty or invalid physicalRoot returns error
// ---------------------------------------------------------------------------
void TestInvalidMount() {
    VFS vfs;

    // Empty virtual root
    auto result1 = vfs.Mount({"", "/some/path", 0});
    assert(result1.IsErr());
    assert(result1.GetError() == ErrorCode::InvalidPath);

    // Empty physical root
    auto result2 = vfs.Mount({"/config", "", 0});
    assert(result2.IsErr());
    assert(result2.GetError() == ErrorCode::InvalidPath);

    // Non-existent physical root
    auto result3 = vfs.Mount({"/config", "/nonexistent_dir_that_does_not_exist_12345", 0});
    assert(result3.IsErr());
    assert(result3.GetError() == ErrorCode::InvalidPath);
}

// ---------------------------------------------------------------------------
// Additional: Subdirectory resolution
// ---------------------------------------------------------------------------
void TestSubdirectoryResolution() {
    const auto dir = CreateTempDir("duct_vfs_test_subdir");
    std::filesystem::create_directories(dir / "sub");
    WriteFile(dir / "sub" / "nested.txt", "nested content");

    VFS vfs;
    assert(vfs.Mount({"/assets", dir, 0}).IsOk());

    auto result = vfs.ReadText("/assets/sub/nested.txt");
    assert(result.IsOk());
    assert(result.Unwrap() == "nested content");

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Additional: Same-priority mount ordering (first-mounted wins)
// ---------------------------------------------------------------------------
void TestSamePriorityFirstMountedWins() {
    const auto dir1 = CreateTempDir("duct_vfs_test_same1");
    const auto dir2 = CreateTempDir("duct_vfs_test_same2");

    WriteFile(dir1 / "file.txt", "first");
    WriteFile(dir2 / "file.txt", "second");

    VFS vfs;
    assert(vfs.Mount({"/data", dir1, 5}).IsOk());
    assert(vfs.Mount({"/data", dir2, 5}).IsOk());

    // Same priority: first-mounted should win
    auto result = vfs.ReadText("/data/file.txt");
    assert(result.IsOk());
    assert(result.Unwrap() == "first");

    RemoveTempDir(dir1);
    RemoveTempDir(dir2);
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------
int main() {
    TestBasicMountAndReadText();
    TestExists();
    TestPathTraversal();
    TestPriorityOrdering();
    TestResolve();
    TestBackslashNormalization();
    TestUnmount();
    TestReadBinary();
    TestClear();
    TestInvalidMount();
    TestSubdirectoryResolution();
    TestSamePriorityFirstMountedWins();

    std::printf("All VFS tests passed.\n");
    return 0;
}
