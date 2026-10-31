#include <gtest/gtest.h>

#include <nlohmann/json.hpp>
#include <regex>
#include <stdexcept>

#include "Log.h"

using namespace sentinel::core;

namespace {

// Captures log lines for the duration of a test and restores the defaults afterwards.
class LogCapture {
 public:
  LogCapture() {
    previous_ = log_level();
    previous_format_ = log_format();
    set_log_format(LogFormat::kJson);  // these tests read the fields back as JSON
    set_log_sink([this](const std::string& line) { lines.push_back(nlohmann::json::parse(line)); });
  }
  ~LogCapture() {
    set_log_sink({});
    set_log_level(previous_);
    set_log_format(previous_format_);
  }
  LogCapture(const LogCapture&) = delete;
  LogCapture& operator=(const LogCapture&) = delete;
  LogCapture(LogCapture&&) = delete;
  LogCapture& operator=(LogCapture&&) = delete;

  std::vector<nlohmann::json> lines;

 private:
  LogLevel previous_;
  LogFormat previous_format_;
};

constexpr Logger kTest{"PlateReader"};

}  // namespace

TEST(Log, EmitsOneJsonObjectWithMessageLevelAndFields) {
  const LogCapture cap;
  set_log_level(LogLevel::kInfo);
  kTest.warn("something odd", {{"camera", "cam1"}, {"track", "7"}});
  ASSERT_EQ(cap.lines.size(), 1U);
  const auto& j = cap.lines[0];
  EXPECT_EQ(j["level"], "WARN");
  EXPECT_EQ(j["msg"], "something odd");
  EXPECT_EQ(j["camera"], "cam1");
  EXPECT_EQ(j["track"], "7");
  EXPECT_TRUE(std::regex_match(j["time"].get<std::string>(),
                               std::regex(R"(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z)")))
      << "millisecond UTC timestamp, got " << j["time"];
}

TEST(Log, LevelThresholdFiltersAndDebugIsOptIn) {
  const LogCapture cap;
  set_log_level(LogLevel::kInfo);
  EXPECT_FALSE(log_enabled(LogLevel::kDebug));
  kTest.debug("hidden");
  kTest.info("shown");
  set_log_level(LogLevel::kDebug);
  EXPECT_TRUE(log_enabled(LogLevel::kDebug));
  kTest.debug("now shown");
  set_log_level(LogLevel::kError);
  kTest.warn("filtered");
  kTest.error("kept");
  ASSERT_EQ(cap.lines.size(), 3U);
  EXPECT_EQ(cap.lines[0]["msg"], "shown");
  EXPECT_EQ(cap.lines[1]["msg"], "now shown");
  EXPECT_EQ(cap.lines[2]["msg"], "kept");
}

TEST(Log, ParsesLevelNamesCaseInsensitively) {
  EXPECT_EQ(parse_log_level("DEBUG"), LogLevel::kDebug);
  EXPECT_EQ(parse_log_level("Info"), LogLevel::kInfo);
  EXPECT_EQ(parse_log_level("warning"), LogLevel::kWarn);
  EXPECT_EQ(parse_log_level("error"), LogLevel::kError);
  EXPECT_FALSE(parse_log_level("verbose").has_value());
}

TEST(Log, InitLoggingReadsLogLevelAndRejectsGarbage) {
  const LogCapture cap;
  init_logging([](std::string_view n) -> std::optional<std::string> {
    return n == "LOG_LEVEL" ? std::optional<std::string>("debug") : std::nullopt;
  });
  EXPECT_EQ(log_level(), LogLevel::kDebug);
  init_logging([](std::string_view n) -> std::optional<std::string> {
    return n == "LOG_LEVEL" ? std::optional<std::string>("loud") : std::nullopt;
  });
  EXPECT_EQ(log_level(), LogLevel::kDebug) << "an unknown value keeps the current level";
  ASSERT_FALSE(cap.lines.empty());
  EXPECT_EQ(cap.lines.back()["level"], "WARN");
}

TEST(Log, InvalidUtf8InAFieldDoesNotThrow) {
  const LogCapture cap;
  set_log_level(LogLevel::kInfo);
  EXPECT_NO_THROW(kTest.info("bad bytes", {{"text", std::string("\xff\xfe plate")}}));
  EXPECT_EQ(cap.lines.size(), 1U) << "OCR text can be arbitrary bytes; logging must survive it";
}

TEST(Log, RedactsCredentialsInUrls) {
  EXPECT_EQ(redact_url("rtsp://admin:s3cret@192.168.1.10:554/stream1"),
            "rtsp://***@192.168.1.10:554/stream1");
  EXPECT_EQ(redact_url("rtsp://admin@cam/stream"), "rtsp://***@cam/stream");
  EXPECT_EQ(redact_url("amqp://u:p@rabbit:5672/"), "amqp://***@rabbit:5672/");
  EXPECT_EQ(redact_url("rtsp://cam.local/live"), "rtsp://cam.local/live");
  EXPECT_EQ(redact_url("/videos/test.mp4"), "/videos/test.mp4");
  // An '@' in the path or query is not a credential separator.
  EXPECT_EQ(redact_url("http://host/path?mail=a@b.c"), "http://host/path?mail=a@b.c");
}

TEST(Log, JsonCarriesTheAppNameAndTheClass) {
  const LogCapture cap;
  set_log_level(LogLevel::kInfo);
  kTest.info("plate locked", {{"plate", "AP29BX2586"}});
  ASSERT_EQ(cap.lines.size(), 1U);
  EXPECT_EQ(cap.lines[0]["app"], "SENTINELAI");
  EXPECT_EQ(cap.lines[0]["class"], "PlateReader");
}

namespace {

// Collects raw text lines (the default format).
class TextCapture {
 public:
  TextCapture() : previous_(log_level()), previous_format_(log_format()) {
    set_log_format(LogFormat::kText);
    set_log_sink([this](const std::string& line) { lines.push_back(line); });
  }
  ~TextCapture() {
    set_log_sink({});
    set_log_level(previous_);
    set_log_format(previous_format_);
  }
  TextCapture(const TextCapture&) = delete;
  TextCapture& operator=(const TextCapture&) = delete;
  TextCapture(TextCapture&&) = delete;
  TextCapture& operator=(TextCapture&&) = delete;

  std::vector<std::string> lines;

 private:
  LogLevel previous_;
  LogFormat previous_format_;
};

}  // namespace

TEST(Log, TextLineHasTimeLevelAppClassMessageAndFields) {
  const TextCapture cap;
  set_log_level(LogLevel::kInfo);
  kTest.warn("plate locked", {{"camera", "cam1"}, {"plate", "AP29BX2586"}});
  ASSERT_EQ(cap.lines.size(), 1U);
  EXPECT_TRUE(std::regex_match(
      cap.lines[0],
      std::regex(R"(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z \| WARN  \| SENTINELAI \| )"
                 R"(PlateReader     \| plate locked \| camera=cam1 plate=AP29BX2586)")))
      << cap.lines[0];
}

TEST(Log, TextQuotesValuesWithSpacesAndOmitsEmptyFieldList) {
  const TextCapture cap;
  set_log_level(LogLevel::kInfo);
  kTest.info("camera started", {{"source", "a b"}, {"empty", ""}});
  kTest.info("no fields");
  ASSERT_EQ(cap.lines.size(), 2U);
  EXPECT_NE(cap.lines[0].find(R"(source="a b" empty="")"), std::string::npos) << cap.lines[0];
  EXPECT_EQ(cap.lines[1].substr(cap.lines[1].size() - 11), "| no fields") << cap.lines[1];
}

TEST(Log, LogFormatIsReadFromTheEnvironment) {
  const TextCapture cap;
  init_logging([](std::string_view n) -> std::optional<std::string> {
    return n == "LOG_FORMAT" ? std::optional<std::string>("JSON") : std::nullopt;
  });
  EXPECT_EQ(log_format(), LogFormat::kJson);
  init_logging([](std::string_view n) -> std::optional<std::string> {
    return n == "LOG_FORMAT" ? std::optional<std::string>("xml") : std::nullopt;
  });
  EXPECT_EQ(log_format(), LogFormat::kJson) << "an unknown value keeps the current format";
  EXPECT_EQ(parse_log_format("text"), LogFormat::kText);
  EXPECT_FALSE(parse_log_format("yaml").has_value());
}

TEST(Log, AFailingSinkNeverThrowsIntoTheCaller) {
  set_log_sink([](const std::string&) { throw std::runtime_error("sink broken"); });
  const Logger log{"Probe"};
  EXPECT_NO_THROW(log.info("shutdown line", {{"camera", "cam-1"}}));
  EXPECT_NO_THROW(log.error("another line"));
  set_log_sink({});
}
