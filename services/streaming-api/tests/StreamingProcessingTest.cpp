#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "StreamingProcessingE2.hpp"

namespace fs = std::filesystem;
using tecflix::streaming::FfmpegTranscoder;
using tecflix::streaming::runProgram;
using tecflix::streaming::sumBytes;

namespace {

class TempDir {
public:
    TempDir() {
        path_ = fs::temp_directory_path() / ("tecflix-proc-" + std::to_string(counter_++) + "-" + std::to_string(::getpid()));
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path_, ec); }
    const fs::path& path() const { return path_; }
private:
    static inline std::atomic<int> counter_{0};
    fs::path path_;
};

bool ffmpegInstalled() { return FfmpegTranscoder("ffmpeg", "ffprobe").available(); }

// Genera un video de prueba con el propio FFmpeg (sin archivos binarios en el repositorio).
bool makeVideo(const fs::path& target, int width, int height, bool audio) {
    std::vector<std::string> args = {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
        "testsrc=duration=2:size=" + std::to_string(width) + "x" + std::to_string(height) + ":rate=15"};
    if (audio) { args.insert(args.end(), {"-f", "lavfi", "-i", "sine=frequency=440:duration=2"}); }
    args.insert(args.end(), {"-c:v", "libx264", "-pix_fmt", "yuv420p"});
    if (audio) args.insert(args.end(), {"-c:a", "aac"});
    args.insert(args.end(), {"-f", "mp4", target.string()});
    return runProgram("ffmpeg", args) == 0;
}

}  // namespace

TEST(RunProgramTest, ReturnsTheExitCode) {
    EXPECT_EQ(runProgram("true", {}), 0);
    EXPECT_EQ(runProgram("false", {}), 1);
}

TEST(RunProgramTest, ReportsAMissingProgram) {
    EXPECT_NE(runProgram("este-programa-no-existe-tecflix", {}), 0);
}

TEST(RunProgramTest, ArgumentsAreNotInterpretedByAShell) {
    TempDir tmp;
    const auto marker = tmp.path() / "creado";
    // Si pasara por un shell, "; touch" crearia el archivo.
    EXPECT_EQ(runProgram("echo", {"hola", ";", "touch", marker.string()}), 0);
    EXPECT_FALSE(fs::exists(marker));
}

TEST(SumBytesTest, CountsFilesAndDirectories) {
    TempDir tmp;
    EXPECT_EQ(sumBytes(tmp.path() / "no-existe"), 0u);
    std::ofstream(tmp.path() / "a.bin", std::ios::binary) << std::string(100, 'a');
    fs::create_directories(tmp.path() / "sub");
    std::ofstream(tmp.path() / "sub" / "b.bin", std::ios::binary) << std::string(50, 'b');
    EXPECT_EQ(sumBytes(tmp.path() / "a.bin"), 100u);
    EXPECT_EQ(sumBytes(tmp.path()), 150u);
}

TEST(FfmpegTranscoderTest, IsUnavailableWhenTheProgramsDoNotExist) {
    EXPECT_FALSE(FfmpegTranscoder("no-existe-ffmpeg", "no-existe-ffprobe").available());
}

TEST(FfmpegTranscoderTest, FailsWithoutTheOriginalFile) {
    TempDir tmp;
    FfmpegTranscoder transcoder("ffmpeg", "ffprobe");
    EXPECT_THROW(transcoder.transcode(tmp.path()), std::runtime_error);
}

TEST(FfmpegTranscoderTest, RejectsAFileThatIsNotAVideo) {
    if (!ffmpegInstalled()) GTEST_SKIP() << "FFmpeg no esta instalado";
    TempDir tmp;
    std::ofstream(tmp.path() / "original.bin", std::ios::binary) << "esto no es un video";
    FfmpegTranscoder transcoder("ffmpeg", "ffprobe");
    EXPECT_THROW(transcoder.transcode(tmp.path()), std::runtime_error);
}

TEST(FfmpegTranscoderTest, ProducesDashAndThumbnailForAVideoWithAudio) {
    if (!ffmpegInstalled()) GTEST_SKIP() << "FFmpeg no esta instalado";
    TempDir tmp;
    ASSERT_TRUE(makeVideo(tmp.path() / "original.bin", 320, 240, true));
    FfmpegTranscoder transcoder("ffmpeg", "ffprobe");
    const auto result = transcoder.transcode(tmp.path());
    EXPECT_TRUE(result.hasAudio);
    EXPECT_EQ(result.videoHeight, 240);
    EXPECT_EQ(result.videoRenditions, 1);
    EXPECT_EQ(result.durationSeconds, 2);
    EXPECT_GT(result.finalBytes, 0u);
    EXPECT_TRUE(fs::is_regular_file(tmp.path() / "dash" / "manifest.mpd"));
    EXPECT_TRUE(fs::is_regular_file(tmp.path() / "dash" / "init-stream0.m4s"));
    EXPECT_TRUE(fs::is_regular_file(tmp.path() / "dash" / "init-stream1.m4s"));
    EXPECT_TRUE(fs::is_regular_file(tmp.path() / "thumbnail.jpg"));
    EXPECT_FALSE(fs::exists(tmp.path() / "dash.tmp"));
    EXPECT_FALSE(fs::exists(tmp.path() / "probe.json"));
    std::ifstream mpd(tmp.path() / "dash" / "manifest.mpd");
    const std::string text{std::istreambuf_iterator<char>(mpd), std::istreambuf_iterator<char>()};
    EXPECT_NE(text.find("<BaseURL>dash/</BaseURL>"), std::string::npos);
}

TEST(FfmpegTranscoderTest, ProducesSeveralRenditionsAndWorksWithoutAudio) {
    if (!ffmpegInstalled()) GTEST_SKIP() << "FFmpeg no esta instalado";
    TempDir tmp;
    ASSERT_TRUE(makeVideo(tmp.path() / "original.bin", 640, 480, false));
    FfmpegTranscoder transcoder("ffmpeg", "ffprobe");
    const auto result = transcoder.transcode(tmp.path());
    EXPECT_FALSE(result.hasAudio);
    EXPECT_EQ(result.videoRenditions, 3);  // 240p, 360p y 480p: nunca por encima del original
    EXPECT_TRUE(fs::is_regular_file(tmp.path() / "dash" / "init-stream2.m4s"));
    EXPECT_FALSE(fs::exists(tmp.path() / "dash" / "init-stream3.m4s"));
}

TEST(FfmpegTranscoderTest, UsesTheNativeHeightWhenTheVideoIsSmallerThan240p) {
    if (!ffmpegInstalled()) GTEST_SKIP() << "FFmpeg no esta instalado";
    TempDir tmp;
    ASSERT_TRUE(makeVideo(tmp.path() / "original.bin", 160, 120, false));
    FfmpegTranscoder transcoder("ffmpeg", "ffprobe");
    const auto result = transcoder.transcode(tmp.path());
    EXPECT_EQ(result.videoRenditions, 1);
    EXPECT_EQ(result.videoHeight, 120);
}

TEST(FfmpegTranscoderTest, FailsWhenFfmpegItselfFails) {
    if (!ffmpegInstalled()) GTEST_SKIP() << "FFmpeg no esta instalado";
    TempDir tmp;
    ASSERT_TRUE(makeVideo(tmp.path() / "original.bin", 320, 240, false));
    // ffprobe real, pero "ffmpeg" apunta a un programa que siempre falla.
    FfmpegTranscoder transcoder("false", "ffprobe");
    EXPECT_THROW(transcoder.transcode(tmp.path()), std::runtime_error);
}
