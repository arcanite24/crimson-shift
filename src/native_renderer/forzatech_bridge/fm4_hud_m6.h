#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <shift/forzatech_render_api.h>

#include "native_renderer/forzatech_bridge/fm4_cars_m4.h"

namespace crimson::native_renderer::forzatech_bridge::fm4_hud {

// =============================================================================
// Verified FM4 USA Retail TU v4 (4D530910, 0.0.4.8) M6 HUD, Scoring, Rules,
// Top Gear Car Bowling, Autocross, Rivals, and 3-2-1 Countdown Offsets.
// Every constant below was verified directly in .local/re/wave3_wave4_re.md and
// .local/generated/default/ (zero guessing, zero hardcoded lap counts).
// =============================================================================

// CScoringManager singleton (*(u32*)0x82DC3844, verified sub_824A47B8 / sub_824A2C40):
inline constexpr uint32_t kScoringManagerSingletonAddr = 0x82DC3844u;
inline constexpr uint32_t kScoringTypeU8Ofs = 596u;         // 0..7 scoring subclass selector
inline constexpr uint32_t kScoringKeepCleanU8Ofs = 597u;
inline constexpr uint32_t kScoringMetricsBeginOfs = 784u;   // std::vector<IScoringMetric*>
inline constexpr uint32_t kScoringMetricsEndOfs = 788u;

// IScoringMetric / CCarScore (vtbl base 0x8202254C, verified sub_824A1AE8 / sub_8249C268):
inline constexpr uint32_t kMetricDriverKeyU32Ofs = 12u;
inline constexpr uint32_t kMetricCarPtrOfs = 16u;
inline constexpr uint32_t kMetricRaceTimeF64Ofs = 48u;
inline constexpr uint32_t kMetricLapStartTimeF64Ofs = 64u;
inline constexpr uint32_t kMetricLastLapTimeF64Ofs = 80u;
inline constexpr uint32_t kMetricBestLapTimeF64Ofs = 88u;
inline constexpr uint32_t kMetricLastLapCleanU8Ofs = 96u;
inline constexpr uint32_t kMetricBestLapCleanU8Ofs = 97u;
inline constexpr uint32_t kMetricCurrLapCleanU8Ofs = 98u;
inline constexpr uint32_t kMetricCompletedLapsU32Ofs = 100u;
inline constexpr uint32_t kMetricPlaceU16Ofs = 108u;

// CTrackProgress (*(u32*)(CCar + 11680), verified sub_823ACB20 / sub_82389710):
inline constexpr uint32_t kCarTrackProgressPtrOfs = 11680u;
inline constexpr uint32_t kTrackProgressContLapF64Ofs = 72u;

// CGameConfig singleton (*(u32*)0x82DC383C) -> sub_822DE6F0 (+444 rules subobject):
// Verified sub_826DEA68 (crimson_shift_recomp.30.cpp:59950) & crimson_shift_recomp.22.cpp:26190.
inline constexpr uint32_t kGameConfigSingletonAddr = 0x82DC383Cu;
inline constexpr uint32_t kGameConfigRulesOfs = 444u;
inline constexpr uint32_t kRulesEventSubtypeU8Ofs = 576u;   // 5 = Autocross
inline constexpr uint32_t kRulesTotalLapsU32Ofs = 580u;     // Passed to CNumLapsEndCondition
inline constexpr uint32_t kRulesGameModeU8Ofs = 588u;       // 6 = Top Gear Bowling, 7 = Autocross

// C321Component singleton (*(u32*)0x82DDB27C, vtbl 0x820031B4, verified sub_822A2C28):
inline constexpr uint32_t kC321SingletonAddr = 0x82DDB27Cu;
inline constexpr uint32_t kC321Vtable = 0x820031B4u;
inline constexpr uint32_t kC321DurationF32Ofs = 8u;
inline constexpr uint32_t kC321ElapsedF64Ofs = 16u;
inline constexpr uint32_t kC321FrozenU8Ofs = 24u;

struct Fm4Ui4ScreenFlags {
  bool hud_947_active = false;
  bool pause_menu_active = false;
  bool rewind_active = false;
  bool prerace_active = false;
  bool postrace_active = false;
  bool menu_or_livery_active = false;
};

inline Fm4Ui4ScreenFlags ClassifyFm4Ui4Screen(std::string_view summary) {
  Fm4Ui4ScreenFlags f{};
  if (summary.empty()) return f;
  f.hud_947_active = (summary.find("947_HUD") != std::string_view::npos);
  f.pause_menu_active = (summary.find("925_PAUSE") != std::string_view::npos ||
                         summary.find("PAUSE") != std::string_view::npos);
  f.rewind_active = (summary.find("REWIND") != std::string_view::npos);
  f.prerace_active = (summary.find("PRERACE") != std::string_view::npos ||
                      summary.find("4_C_INI") != std::string_view::npos);
  f.postrace_active = (summary.find("POSTRACE") != std::string_view::npos ||
                       summary.find("RESULTS") != std::string_view::npos);
  f.menu_or_livery_active =
      !f.hud_947_active || f.pause_menu_active || f.prerace_active || f.postrace_active ||
      (summary.find("LIVERY") != std::string_view::npos) ||
      (summary.find("BUY_") != std::string_view::npos) ||
      (summary.find("TRK_") != std::string_view::npos);
  return f;
}

template <typename ReadU32Fn>
inline bool ReadGuestF64(uint32_t addr, ReadU32Fn&& rd_u32, double& out) {
  uint32_t hi = 0u, lo = 0u;
  if (!rd_u32(addr, hi) || !rd_u32(addr + 4u, lo)) return false;
  const uint64_t bits = (uint64_t(hi) << 32u) | uint64_t(lo);
  std::memcpy(&out, &bits, sizeof(out));
  return std::isfinite(out);
}

// Evaluates exact TU4 C321Component::GetRemaining (sub_822A2C28).
template <typename ReadU32Fn, typename ReadU8Fn, typename ReadF32Fn>
inline bool ExtractFm4Countdown(ReadU32Fn&& rd_u32, ReadU8Fn&& rd_u8, ReadF32Fn&& rd_f32,
                                uint8_t& out_digit, float& out_progress_01) {
  out_digit = 0u;
  out_progress_01 = 0.0f;
  uint32_t c321 = 0u;
  if (!rd_u32(kC321SingletonAddr, c321) || !c321) return false;
  uint32_t vtbl = 0u;
  if (!rd_u32(c321, vtbl) || vtbl != kC321Vtable) return false;

  float duration_s = 0.0f;
  double elapsed_s = 0.0;
  uint8_t frozen = 0u;
  if (!rd_f32(c321 + kC321DurationF32Ofs, duration_s) || !std::isfinite(duration_s) ||
      duration_s <= 0.0f || duration_s > 15.0f) {
    return false;
  }
  if (!ReadGuestF64(c321 + kC321ElapsedF64Ofs, rd_u32, elapsed_s)) return false;
  (void)rd_u8(c321 + kC321FrozenU8Ofs, frozen);

  const float rem = frozen ? duration_s
                           : std::clamp(float(double(duration_s) - elapsed_s), 0.0f, duration_s);
  if (rem > 0.001f) {
    const int digit = std::clamp(int(std::ceil(rem)), 1, 3);
    out_digit = static_cast<uint8_t>(digit);
    const float frac = rem - std::floor(rem);
    out_progress_01 = (frac > 1e-4f) ? (1.0f - frac) : 0.0f;
    return true;
  }
  const double post = elapsed_s - double(duration_s);
  if (post >= 0.0 && post < 0.85) {
    out_digit = 4u;  // "GO!"
    out_progress_01 = std::clamp(float(post / 0.85), 0.0f, 1.0f);
    return true;
  }
  return false;
}

struct Fm4HudExtractContext {
  uint32_t race_session_addr = 0u;
  bool hud_enabled = false;
  bool is_showroom = false;
  bool is_paused = false;
  bool is_rewinding = false;
  bool negate_world_z = false;
  uint32_t total_coll_objs = 0u;
  uint32_t disturbed_coll_objs = 0u;
  const std::vector<fm4_cars::Fm4ExtractedCar>* extracted_cars = nullptr;
};

// Populates ShiftDrivingHudState + ShiftCircuitHudExt + ShiftMinimapBlip[] directly
// from verified FM4 TU4 guest memory. Never hardcodes lap counts or race rules.
template <typename ReadU32Fn, typename ReadU16Fn, typename ReadU8Fn, typename ReadF32Fn>
bool ExtractFm4HudState(const Fm4HudExtractContext& ctx, ReadU32Fn&& rd_u32, ReadU16Fn&& rd_u16,
                        ReadU8Fn&& rd_u8, ReadF32Fn&& rd_f32, ShiftDrivingHudState& out_hud,
                        ShiftCircuitHudExt& out_ext, std::vector<ShiftMinimapBlip>& out_blips) {
  out_hud = {};
  out_ext = {};
  out_blips.clear();
  out_ext.fuel_fraction = 1.0f;
  out_ext.clean_lap = 1u;

  if (!ctx.hud_enabled || ctx.is_showroom || !ctx.extracted_cars || ctx.extracted_cars->empty()) {
    return false;
  }

  // Locate player car (index 0 or first is_player).
  const fm4_cars::Fm4ExtractedCar* player = &(*ctx.extracted_cars)[0];
  for (const auto& ec : *ctx.extracted_cars) {
    if (ec.state.is_player != 0u) {
      player = &ec;
      break;
    }
  }

  out_hud.enabled = 1u;
  out_hud.metric_units = 0u;  // USA retail default MPH; host can override if profile metric
  out_hud.in_race = (ctx.race_session_addr != 0u) ? 1u : 0u;
  out_hud.circuit = 1u;
  out_hud.show_minimap = 1u;
  out_hud.speed_mps = std::max(0.0f, player->state.speed_mps);
  out_hud.gear = player->state.gear;
  out_hud.player_x = player->state.position[0];
  out_hud.player_z = player->state.position[2];
  out_hud.total_cars = static_cast<int32_t>(ctx.extracted_cars->size());
  out_hud.place = 1;
  out_hud.lap = 1;
  out_hud.total_laps = 0;  // Derived dynamically from CGameConfig (+444+580), never hardcoded!

  // Heading from player quaternion forward vector (+Z axis).
  {
    const float x = player->state.orientation_quat[0];
    const float y = player->state.orientation_quat[1];
    const float z = player->state.orientation_quat[2];
    const float w = player->state.orientation_quat[3];
    const float fz_x = 2.0f * (x * z + w * y);
    const float fz_z = 1.0f - 2.0f * (x * x + y * y);
    out_hud.player_heading_rad = std::atan2(fz_x, fz_z);
  }

  // Exact live RPM / Redline / Max RPM from ICarDynamics (verified fm4_cars_m4.h).
  constexpr float kRadSToRpm = 9.549296585513721f;
  if (player->car_addr != 0u) {
    uint32_t dyn = 0u;
    if (rd_u32(player->car_addr + fm4_cars::kCarDynamicsPtrOfs, dyn) && dyn != 0u) {
      float omega = 0.0f, max_rads = 0.0f, red_rads = 0.0f;
      if (rd_f32(dyn + fm4_cars::kDynEngineOmegaOfs, omega) && std::isfinite(omega)) {
        out_hud.rpm = std::max(0.0f, omega * kRadSToRpm);
      }
      if (rd_f32(dyn + fm4_cars::kDynMaxRadsOfs, max_rads) && std::isfinite(max_rads) &&
          max_rads > 50.0f) {
        out_hud.max_rpm = max_rads * kRadSToRpm;
      }
      if (rd_f32(dyn + fm4_cars::kDynRedlineRadsOfs, red_rads) && std::isfinite(red_rads) &&
          red_rads > 50.0f) {
        out_hud.redline_rpm = red_rads * kRadSToRpm;
      }
    }
    if (out_hud.max_rpm <= 100.0f) out_hud.max_rpm = 9000.0f;
    if (out_hud.redline_rpm <= 100.0f) out_hud.redline_rpm = out_hud.max_rpm * 0.85f;
    if (out_hud.rpm <= 1.0f && player->state.rpm_norm > 0.0f) {
      out_hud.rpm = player->state.rpm_norm * out_hud.redline_rpm;
    }

    // Continuous lap progress from CTrackProgress (*(CCar + 11680) + 72).
    uint32_t trk_prog = 0u;
    if (rd_u32(player->car_addr + kCarTrackProgressPtrOfs, trk_prog) && trk_prog != 0u) {
      double cont_lap = 0.0;
      if (ReadGuestF64(trk_prog + kTrackProgressContLapF64Ofs, rd_u32, cont_lap) &&
          cont_lap >= 0.0 && cont_lap < 1000.0) {
        out_hud.progress_01 = static_cast<float>(cont_lap - std::floor(cont_lap));
      }
    }
  }

  // Read live CGameConfig -> SRaceRulesConfig (+444): total_laps (+580), Bowling (+588==6),
  // Autocross (+576==5 || +588==7). Zero hardcoded lap counts!
  uint32_t cfg_ptr = 0u;
  if (rd_u32(kGameConfigSingletonAddr, cfg_ptr) && cfg_ptr != 0u) {
    const uint32_t rules = cfg_ptr + kGameConfigRulesOfs;
    uint32_t cfg_laps = 0u;
    if (rd_u32(rules + kRulesTotalLapsU32Ofs, cfg_laps) && cfg_laps > 0u && cfg_laps <= 999u) {
      out_hud.total_laps = static_cast<int32_t>(cfg_laps);
    }
    uint8_t ev_sub = 0u, gm_code = 0u;
    (void)rd_u8(rules + kRulesEventSubtypeU8Ofs, ev_sub);
    (void)rd_u8(rules + kRulesGameModeU8Ofs, gm_code);
    if (gm_code == 6u) {
      out_ext.challenge_mode = 2u;  // Top Gear Car Bowling
      out_ext.pins_knocked =
          static_cast<uint16_t>(std::min<uint32_t>(ctx.disturbed_coll_objs, 65535u));
      // Do not substitute total track collision objects (e.g. 1811 barriers/cones/signs) for pin
      // count; leave pins_total=0 unless retail pin total is explicitly present.
      out_ext.pins_total = 0u;
    } else if (ev_sub == 5u || gm_code == 7u) {
      out_ext.challenge_mode = 3u;  // Autocross
    }
  }

  // Read live CScoringManager (0x82DC3844) -> IScoringMetric[] for race_time, lap_times,
  // clean_lap flags, completed_laps, place, Bowling points score, and Rivals best-lap delta!
  const bool is_points_challenge = (out_ext.challenge_mode == 2u || out_ext.challenge_mode == 3u);
  uint32_t smgr = 0u;
  if (rd_u32(kScoringManagerSingletonAddr, smgr) && smgr != 0u) {
    uint8_t scoring_type = 0u;
    (void)rd_u8(smgr + kScoringTypeU8Ofs, scoring_type);
    uint32_t m_begin = 0u, m_end = 0u;
    if (rd_u32(smgr + kScoringMetricsBeginOfs, m_begin) &&
        rd_u32(smgr + kScoringMetricsEndOfs, m_end) && m_begin != 0u && m_end > m_begin) {
      const uint32_t m_count = std::min<uint32_t>((m_end - m_begin) / 4u, 32u);
      // Use CScoringManager's active competitor metric count as total_cars so Hot Lap /
      // Rivals ghost cars in CRaceSession are excluded (matches Xenos 1/1 vs 12-car 1/12).
      if (m_count > 0u && m_count <= 16u) {
        out_hud.total_cars = static_cast<int32_t>(m_count);
      }
      uint32_t player_metric = 0u;
      double best_rival_lap = 0.0;
      for (uint32_t i = 0u; i < m_count; ++i) {
        uint32_t mp = 0u;
        if (!rd_u32(m_begin + i * 4u, mp) || !mp) continue;
        uint32_t mcar = 0u;
        (void)rd_u32(mp + kMetricCarPtrOfs, mcar);
        if (mcar == player->car_addr && player->car_addr != 0u) {
          player_metric = mp;
        } else {
          double rival_best = 0.0;
          if (ReadGuestF64(mp + kMetricBestLapTimeF64Ofs, rd_u32, rival_best) &&
              rival_best > 1.0 && rival_best < 3600.0) {
            if (best_rival_lap <= 0.0 || rival_best < best_rival_lap) {
              best_rival_lap = rival_best;
            }
          }
        }
      }
      if (!player_metric && m_count > 0u) {
        (void)rd_u32(m_begin, player_metric);
      }
      if (player_metric) {
        double rval = 0.0, lstart = 0.0, llap = 0.0, blap = 0.0;
        if (ReadGuestF64(player_metric + kMetricRaceTimeF64Ofs, rd_u32, rval) && rval >= 0.0) {
          if (is_points_challenge) {
            // In CPointsScore / Top Gear Car Bowling, IScoringMetric + 48 holds cumulative points
            // (e.g. 14400 pts after 24 pins), not elapsed race seconds!
            if (rval <= 1.0e9) {
              out_ext.challenge_score = static_cast<uint32_t>(std::llround(rval));
            }
          } else if (rval < 86400.0) {
            out_hud.race_time_s = rval;
          }
        }
        if (!is_points_challenge) {
          if (ReadGuestF64(player_metric + kMetricLapStartTimeF64Ofs, rd_u32, lstart) &&
              lstart >= 0.0 && lstart <= out_hud.race_time_s) {
            out_hud.current_lap_s = std::max(0.0, out_hud.race_time_s - lstart);
          } else {
            out_hud.current_lap_s = out_hud.race_time_s;
          }
        }
        if (ReadGuestF64(player_metric + kMetricLastLapTimeF64Ofs, rd_u32, llap) && llap > 0.0 &&
            llap < 86400.0) {
          out_hud.last_lap_s = llap;
          out_ext.last_lap_s = static_cast<float>(llap);
        }
        if (ReadGuestF64(player_metric + kMetricBestLapTimeF64Ofs, rd_u32, blap) && blap > 0.0 &&
            blap < 86400.0) {
          out_hud.best_lap_s = blap;
          out_ext.best_lap_s = static_cast<float>(blap);
        }
        uint8_t curr_clean = 1u;
        if (rd_u8(player_metric + kMetricCurrLapCleanU8Ofs, curr_clean)) {
          out_ext.clean_lap = curr_clean ? 1u : 0u;
        }
        uint32_t comp_laps = 0u;
        if (rd_u32(player_metric + kMetricCompletedLapsU32Ofs, comp_laps) && comp_laps < 1000u) {
          const int32_t cur_lap = int32_t(comp_laps) + 1;
          out_hud.lap = (out_hud.total_laps > 0) ? std::min(cur_lap, out_hud.total_laps) : cur_lap;
        }
        uint16_t raw_place = 0u;
        if (rd_u16(player_metric + kMetricPlaceU16Ofs, raw_place) && raw_place > 0u &&
            raw_place <= 16u) {
          out_hud.place = int32_t(raw_place);
        }
        if (out_ext.challenge_mode == 0u && scoring_type == 1u && best_rival_lap > 0.0) {
          out_ext.challenge_mode = 1u;  // Rivals / Hot Lap best-lap comparison
          out_ext.rival_gap_s =
              (out_hud.best_lap_s > 0.0) ? float(out_hud.best_lap_s - best_rival_lap) : 0.0f;
          std::snprintf(out_ext.rival_name, sizeof(out_ext.rival_name), "RIVAL");
        }
        if (out_hud.best_lap_s > 0.0 && out_hud.last_lap_s > 0.0) {
          out_ext.lap_split_delta_s = float(out_hud.last_lap_s - out_hud.best_lap_s);
        }
      }
    }
  }

  // Fallback race_time from CRaceSession + 616 when CScoringManager hasn't ticked yet.
  if (out_hud.race_time_s <= 0.0 && ctx.race_session_addr != 0u) {
    double sess_t = 0.0;
    if (ReadGuestF64(ctx.race_session_addr + fm4_cars::kRaceSessionRaceTimeF64Ofs, rd_u32,
                     sess_t) &&
        sess_t >= 0.0 && sess_t < 86400.0) {
      out_hud.race_time_s = sess_t;
      out_hud.current_lap_s = sess_t;
    }
  }

  // Exact 3-2-1 countdown from C321Component (0x82DDB27C).
  (void)ExtractFm4Countdown(rd_u32, rd_u8, rd_f32, out_hud.countdown_digit,
                            out_hud.countdown_progress_01);

  // Minimap blips for all active race cars (excluding player).
  out_blips.reserve(ctx.extracted_cars->size());
  for (size_t i = 0; i < ctx.extracted_cars->size(); ++i) {
    const auto& ec = (*ctx.extracted_cars)[i];
    if (&ec == player) continue;
    ShiftMinimapBlip b{};
    b.world_x = ec.state.position[0];
    b.world_y = static_cast<float>(ec.state.position[1]);
    b.world_z = ec.state.position[2];
    const float qx = ec.state.orientation_quat[0];
    const float qy = ec.state.orientation_quat[1];
    const float qz = ec.state.orientation_quat[2];
    const float qw = ec.state.orientation_quat[3];
    b.heading_rad = std::atan2(2.0f * (qx * qz + qw * qy), 1.0f - 2.0f * (qx * qx + qy * qy));
    b.kind = 1u;                  // Race opponent
    b.color_rgba = 0xFFE8E8E8u;   // Crisp light grey/white opponent blip
    out_blips.push_back(b);
  }
  out_hud.blip_count = static_cast<uint32_t>(out_blips.size());
  out_hud.blips = out_blips.empty() ? nullptr : out_blips.data();
  return true;
}

}  // namespace crimson::native_renderer::forzatech_bridge::fm4_hud
