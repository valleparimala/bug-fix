#include <gtest/gtest.h>

#include <map>
#include <string>

#include "GoldenData.hpp"
#include "core/Config.hpp"

using sentinel::core::AppConfig;
using sentinel::core::ConfigError;
using sentinel::core::EnvLookup;

namespace {

EnvLookup from_map(std::map<std::string, std::string> vars) {
  return [vars = std::move(vars)](std::string_view name) -> std::optional<std::string> {
    const auto it = vars.find(std::string(name));
    if (it == vars.end()) return std::nullopt;
    return it->second;
  };
}

}  // namespace

TEST(Config, DefaultsMatchPythonAppConfig) {
  const AppConfig c = AppConfig::from_env(from_map({{"RABBITMQ_URL", "amqp://x"}}));
  const auto& py = sentinel::testing::golden()["config_defaults"];

  EXPECT_EQ(c.rabbitmq_exchange, py["rabbitmq_exchange"].get<std::string>());
  EXPECT_EQ(c.rabbitmq_frames_queue, py["rabbitmq_frames_queue"].get<std::string>());
  EXPECT_EQ(c.use_gpu, py["use_gpu"].get<bool>());
  EXPECT_DOUBLE_EQ(c.conf_vehicle, py["conf_vehicle"].get<double>());
  EXPECT_DOUBLE_EQ(c.conf_plate, py["conf_plate"].get<double>());
  EXPECT_DOUBLE_EQ(c.ocr_min_conf, py["ocr_min_conf"].get<double>());
  EXPECT_EQ(c.min_ocr_text_len, py["min_ocr_text_len"].get<int>());
  EXPECT_EQ(c.gpu_memory_mb, py["gpu_memory_mb"].get<int>());
  EXPECT_EQ(c.cpu_threads, py["cpu_threads"].get<int>());
  EXPECT_EQ(c.preprocess_target_size, py["preprocess_target_size"].get<int>());
  EXPECT_EQ(c.stage1_model_dir, py["stage1_model_dir"].get<std::string>());
  EXPECT_EQ(c.stage2_model_dir, py["stage2_model_dir"].get<std::string>());
  EXPECT_DOUBLE_EQ(c.nms_threshold, py["nms_threshold"].get<double>());
  EXPECT_EQ(c.min_box_w, py["min_box_w"].get<int>());
  EXPECT_EQ(c.min_box_h, py["min_box_h"].get<int>());
  EXPECT_DOUBLE_EQ(c.vehicle_crop_padding, py["vehicle_crop_padding"].get<double>());
  EXPECT_DOUBLE_EQ(c.plate_crop_padding, py["plate_crop_padding"].get<double>());
  EXPECT_DOUBLE_EQ(c.tall_vehicle_area_threshold, py["tall_vehicle_area_threshold"].get<double>());
  EXPECT_DOUBLE_EQ(c.tall_vehicle_slice_ratio, py["tall_vehicle_slice_ratio"].get<double>());
  EXPECT_DOUBLE_EQ(c.plate_min_aspect, py["plate_min_aspect"].get<double>());
  EXPECT_DOUBLE_EQ(c.plate_max_aspect, py["plate_max_aspect"].get<double>());
  EXPECT_DOUBLE_EQ(c.plate_max_area_ratio, py["plate_max_area_ratio"].get<double>());
  EXPECT_DOUBLE_EQ(c.plate_suspicious_area_ratio, py["plate_suspicious_area_ratio"].get<double>());
  EXPECT_EQ(c.min_plate_pct_w, py["min_plate_pct_w"].get<int>());
  EXPECT_EQ(c.min_plate_pct_h, py["min_plate_pct_h"].get<int>());
  EXPECT_DOUBLE_EQ(c.plate_lock_score, py["plate_lock_score"].get<double>());
  EXPECT_EQ(c.category_buffer_size, py["category_buffer_size"].get<int>());
  EXPECT_DOUBLE_EQ(c.track_grace_sec, py["track_grace_sec"].get<double>());
  EXPECT_DOUBLE_EQ(c.stitch_min_iou, py["stitch_min_iou"].get<double>());
  EXPECT_DOUBLE_EQ(c.stitch_max_center_dist, py["stitch_max_center_dist"].get<double>());
  EXPECT_EQ(c.bytetrack_lost_buffer, py["bytetrack_lost_buffer"].get<int>());
  EXPECT_DOUBLE_EQ(c.bytetrack_min_matching_threshold,
                   py["bytetrack_min_matching_threshold"].get<double>());
  EXPECT_EQ(c.bytetrack_frame_rate, py["bytetrack_frame_rate"].get<int>());
  EXPECT_DOUBLE_EQ(c.new_track_maturity_sec, py["new_track_maturity_sec"].get<double>());
  EXPECT_DOUBLE_EQ(c.event_heartbeat_seconds, py["event_heartbeat_seconds"].get<double>());
}

TEST(Config, EnvironmentOverridesDefaults) {
  const AppConfig c = AppConfig::from_env(from_map({{"RABBITMQ_URL", "amqp://x"},
                                                    {"USE_GPU", "true"},
                                                    {"CONF_VEHICLE", "0.65"},
                                                    {"CPU_THREADS", "8"},
                                                    {"STAGE1_MODEL_DIR", "/models/s1"}}));
  EXPECT_TRUE(c.use_gpu);
  EXPECT_DOUBLE_EQ(c.conf_vehicle, 0.65);
  EXPECT_EQ(c.cpu_threads, 8);
  EXPECT_EQ(c.stage1_model_dir, "/models/s1");
}

TEST(Config, BoolAcceptsPydanticSpellings) {
  for (const char* yes : {"1", "true", "TRUE", "yes", "on", " t "}) {
    EXPECT_TRUE(AppConfig::from_env(from_map({{"RABBITMQ_URL", "u"}, {"USE_GPU", yes}})).use_gpu)
        << yes;
  }
  for (const char* no : {"0", "false", "False", "no", "off", "n"}) {
    EXPECT_FALSE(AppConfig::from_env(from_map({{"RABBITMQ_URL", "u"}, {"USE_GPU", no}})).use_gpu)
        << no;
  }
}

TEST(Config, MissingRequiredUrlThrows) {
  EXPECT_THROW(AppConfig::from_env(from_map({})), ConfigError);
  EXPECT_THROW(AppConfig::from_env(from_map({{"RABBITMQ_URL", "   "}})), ConfigError);
}

TEST(Config, UnparsableValuesThrow) {
  const auto bad = [](const char* var, const char* value) {
    return from_map({{"RABBITMQ_URL", "u"}, {var, value}});
  };
  EXPECT_THROW(AppConfig::from_env(bad("CPU_THREADS", "four")), ConfigError);
  EXPECT_THROW(AppConfig::from_env(bad("CPU_THREADS", "4x")), ConfigError);
  EXPECT_THROW(AppConfig::from_env(bad("CONF_VEHICLE", "high")), ConfigError);
  EXPECT_THROW(AppConfig::from_env(bad("USE_GPU", "maybe")), ConfigError);
  EXPECT_THROW(AppConfig::from_env(bad("CPU_THREADS", "")), ConfigError);
}

TEST(Config, OutOfRangeValuesThrow) {
  const auto bad = [](const char* var, const char* value) {
    return from_map({{"RABBITMQ_URL", "u"}, {var, value}});
  };
  EXPECT_THROW(AppConfig::from_env(bad("CONF_VEHICLE", "1.5")), ConfigError);
  EXPECT_THROW(AppConfig::from_env(bad("CPU_THREADS", "0")), ConfigError);
  EXPECT_THROW(AppConfig::from_env(bad("CATEGORY_BUFFER_SIZE", "0")), ConfigError);
}

TEST(Config, DescribeRedactsSecrets) {
  const AppConfig c = AppConfig::from_env(from_map({{"RABBITMQ_URL", "amqp://user:secret@h/"}}));
  const std::string text = c.describe();
  EXPECT_EQ(text.find("secret"), std::string::npos);
  EXPECT_NE(text.find("RABBITMQ_URL=<redacted>"), std::string::npos);
}
