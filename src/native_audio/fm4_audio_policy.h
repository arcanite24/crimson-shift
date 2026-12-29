#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace crimson::native_audio::fm4_audio {

// =============================================================================
// Verified FM4 USA Retail TU v4 (4D530910, 0.0.4.8) M7 Audio Addresses & Layout.
// Every offset below was verified in .local/re/wave3_wave4_re.md Section 5 and
// .local/generated/default/ (zero guessing, zero Q020 oscillators).
// =============================================================================

inline constexpr uint32_t kAudioEngineSingletonAddr = 0x82DC3868u;           // CAudioEngine* (vtbl 0x82007D7C)
inline constexpr uint32_t kAudioEngineVtable = 0x82007D7Cu;
inline constexpr uint32_t kAudioManagerDeferredSingletonAddr = 0x82DC4278u;  // CAudioManagerDeferred* (+12 CAudioManager*)

// Verified TU4 audio entry points:
inline constexpr uint32_t kFnAudioEngineUpdate = 0x822B87A0u;          // CAudioEngine::Update
inline constexpr uint32_t kFnAudioMgrDefUpdate = 0x82387418u;          // CAudioManagerDeferred::Update (r8=0 droppable)
inline constexpr uint32_t kFnAudioMgrDefUndroppable = 0x823A6610u;     // CAudioManagerDeferred::UndroppableUpdate (r8=1 NEVER throttle!)
inline constexpr uint32_t kFnCarAudioDefUpdate = 0x82351BB0u;          // CCarAudioDeferred::Update (r8=0 droppable)
inline constexpr uint32_t kFnCarAudioDefUndroppable = 0x82A819D0u;     // CCarAudioDeferred::UndroppableUpdate (r8=1 NEVER throttle!)
inline constexpr uint32_t kFnCarAudioDefMute = 0x82A81900u;            // CCarAudioDeferred::Mute (r8=1 NEVER throttle!)
inline constexpr uint32_t kFnLoadAutoVistaProject = 0x823CAE18u;       // CAudioManager::LoadAutoVistaProject
inline constexpr uint32_t kFnLoadVoBankDlc = 0x823C3308u;              // Loads Game:\Media\Audio\VO\EN\VO_DLC.fev

// Verified CAudioEngine field offsets (0x828CB460 AudioEngineConfig.xml, 0x823956B8, 0x823973B8):
inline constexpr uint32_t kAudioEngineMasterVolOfs = 220u;             // f32 masterVolume
inline constexpr uint32_t kAudioEnginePausedU8Ofs = 913u;              // u8 is_game_paused
inline constexpr uint32_t kAudioEngineMenuSoundFxOfs = 1368u;          // f32 MenuSoundFX (PROTECTED — NEVER mute!)
inline constexpr uint32_t kAudioEngineVoDuckStartOfs = 1584u;          // f32 world_fade_start
inline constexpr uint32_t kAudioEngineVoDuckTargetOfs = 1588u;         // f32 world_fade_target
inline constexpr uint32_t kAudioEngineVoDuckScalarOfs = 1592u;         // f32 live VO/world duck scalar [0..1]
inline constexpr uint32_t kAudioEngineVoDuckDurationOfs = 1596u;       // f32 duration_s

// 14 driving/world gain offsets (+1396..+1448, stride 4) — zeroed ONLY during active native
// driving isolation and restored immediately on exit. Includes FM4's new gameActiveAero (+1432)!
inline constexpr std::array<uint32_t, 14> kIsolatableDrivingGainOffsets = {
    1396u,  // gamePlayerEngine
    1400u,  // gameOpponentEngine
    1404u,  // gameTransmission
    1408u,  // gameEngineDamage
    1412u,  // gameBackfire
    1416u,  // gameSuperCharger
    1420u,  // gameTurbo
    1424u,  // gameSuspension
    1428u,  // gameCarWind
    1432u,  // gameActiveAero (NEW in FM4 vs FM3!)
    1436u,  // gameTire
    1440u,  // gameCollision
    1444u,  // gameAmbientDynamic
    1448u,  // gameAmbientStatic
};
inline constexpr uint32_t kAudioEngineGameMusicOfs = 1452u;  // gameMusic (only isolate if native music active)

// 5 strictly PROTECTED offsets — MUST NEVER be zeroed so 6ch guest UI4 clicks, 3-2-1 countdown,
// Rewind SFX, Homespace/Autovista Clarkson VO, and menu music remain 100% intact!
inline constexpr std::array<uint32_t, 5> kProtectedUiGainOffsets = {
    1368u,  // MenuSoundFX
    1456u,  // menuMusic
    1460u,  // menuMovieMusic
    1464u,  // menuUI
    1468u,  // gameUI
};

inline constexpr bool IsProtectedGainOffset(uint32_t ofs) {
  for (uint32_t p : kProtectedUiGainOffsets) {
    if (p == ofs) return true;
  }
  return false;
}

// Pure selective category isolation state (saves original retail XML gains and restores on exit).
struct SelectiveIsolationState {
  bool isolated = false;
  bool game_music_isolated = false;
  uint32_t last_engine_addr = 0u;
  std::array<float, kIsolatableDrivingGainOffsets.size()> saved_driving{};
  float saved_game_music = 0.7f;

  template <typename ReadF32Fn, typename WriteF32Fn>
  void Sync(uint32_t engine_addr, bool want_isolate_driving, bool want_isolate_music,
            ReadF32Fn&& rd_f32, WriteF32Fn&& wr_f32) {
    if (engine_addr < 0x10000u) return;
    if (engine_addr != last_engine_addr) {
      isolated = false;
      game_music_isolated = false;
      last_engine_addr = engine_addr;
    }

    if (want_isolate_driving) {
      if (!isolated) {
        for (size_t i = 0; i < kIsolatableDrivingGainOffsets.size(); ++i) {
          float cur = 0.0f;
          if (rd_f32(engine_addr + kIsolatableDrivingGainOffsets[i], cur) && std::isfinite(cur) &&
              cur >= 0.0f && cur <= 4.0f) {
            saved_driving[i] = cur;
          } else {
            saved_driving[i] = 0.5f;
          }
        }
        isolated = true;
      }
      for (uint32_t ofs : kIsolatableDrivingGainOffsets) {
        wr_f32(engine_addr + ofs, 0.0f);
      }
    } else if (isolated) {
      for (size_t i = 0; i < kIsolatableDrivingGainOffsets.size(); ++i) {
        wr_f32(engine_addr + kIsolatableDrivingGainOffsets[i], saved_driving[i]);
      }
      isolated = false;
    }

    if (want_isolate_driving && want_isolate_music) {
      if (!game_music_isolated) {
        float cur = 0.7f;
        if (rd_f32(engine_addr + kAudioEngineGameMusicOfs, cur) && std::isfinite(cur) &&
            cur >= 0.0f && cur <= 4.0f) {
          saved_game_music = cur;
        }
        game_music_isolated = true;
      }
      wr_f32(engine_addr + kAudioEngineGameMusicOfs, 0.0f);
    } else if (game_music_isolated) {
      wr_f32(engine_addr + kAudioEngineGameMusicOfs, saved_game_music);
      game_music_isolated = false;
    }
  }
};

// Pure selective droppable-only throttle policy (NEVER throttles r8==1 undroppables!).
inline bool ShouldThrottleDeferredAudioUpdate(uint32_t guest_fn_addr, bool is_droppable_r8_zero,
                                              bool native_driving_active, uint64_t call_index,
                                              uint32_t stride = 4u) {
  if (!native_driving_active || !is_droppable_r8_zero) return false;
  if (guest_fn_addr == kFnAudioMgrDefUndroppable || guest_fn_addr == kFnCarAudioDefUndroppable ||
      guest_fn_addr == kFnCarAudioDefMute) {
    return false;
  }
  if (stride <= 1u) return false;
  // Keep 1 of every `stride` droppable calls so guest audio state stays coherent with 0 stalls.
  return (call_index % stride) != 0u;
}

// Rejects UI thumbnail studio worlds so thumbnail captures never kill active world audio.
inline bool ShouldAllowAudioWorldSwitch(std::string_view world_name) {
  if (world_name.empty()) return false;
  if (world_name.find("UIThumbnail") != std::string_view::npos ||
      world_name.find("UIThumBig") != std::string_view::npos ||
      world_name.find("uithumbnail") != std::string_view::npos ||
      world_name.find("uithumbig") != std::string_view::npos) {
    return false;
  }
  return true;
}

inline uint32_t BSwap32(uint32_t v) {
  return ((v & 0x000000FFu) << 24u) | ((v & 0x0000FF00u) << 8u) |
         ((v & 0x00FF0000u) >> 8u) | ((v & 0xFF000000u) >> 24u);
}

inline float ReadBeFloat(uint32_t be_word) {
  const uint32_t host = BSwap32(be_word);
  float f = 0.0f;
  std::memcpy(&f, &host, sizeof(f));
  return std::isfinite(f) ? f : 0.0f;
}

inline uint32_t WriteBeFloat(float f) {
  if (!std::isfinite(f)) f = 0.0f;
  uint32_t host = 0u;
  std::memcpy(&host, &f, sizeof(host));
  return BSwap32(host);
}

// Mixes native stereo interleaved float32 PCM into Xbox 360 6-channel planar big-endian float
// XAudioRenderDriver block (`[ch0:frames][ch1:frames]...[ch5:frames]`).
// - `replace_all_6ch == false` (Driving): additively mixes native L/R onto FL (ch0) / FR (ch1),
//   leaving guest UI4 clicks, 3-2-1 countdown, Rewind SFX, and Clarkson/DLC VO in ch0..5 intact!
// - `replace_all_6ch == true` (Native FMV): replaces FL/FR and zeroes C/LFE/SL/SR (ch2..5).
inline void MixNativeStereoIntoGuestPlanar6ChBe(uint32_t* guest_6ch_be,
                                                const float* native_interleaved_lr,
                                                uint32_t frames, bool replace_all_6ch,
                                                float native_gain = 1.0f) {
  if (!guest_6ch_be || !native_interleaved_lr || frames == 0u) return;
  uint32_t* ch0 = guest_6ch_be;
  uint32_t* ch1 = guest_6ch_be + frames;
  for (uint32_t i = 0u; i < frames; ++i) {
    const float nl = std::isfinite(native_interleaved_lr[i * 2u + 0u])
                         ? (native_interleaved_lr[i * 2u + 0u] * native_gain)
                         : 0.0f;
    const float nr = std::isfinite(native_interleaved_lr[i * 2u + 1u])
                         ? (native_interleaved_lr[i * 2u + 1u] * native_gain)
                         : 0.0f;
    const float gl = replace_all_6ch ? 0.0f : ReadBeFloat(ch0[i]);
    const float gr = replace_all_6ch ? 0.0f : ReadBeFloat(ch1[i]);
    ch0[i] = WriteBeFloat(std::clamp(gl + nl, -0.999f, 0.999f));
    ch1[i] = WriteBeFloat(std::clamp(gr + nr, -0.999f, 0.999f));
  }
  if (replace_all_6ch) {
    for (uint32_t ch = 2u; ch < 6u; ++ch) {
      std::memset(guest_6ch_be + ch * frames, 0, size_t(frames) * sizeof(uint32_t));
    }
  }
}

// Guest-state-driven collision & landing event detector (zero guessing: driven by guest
// CWorldCollObjMan disturbed count delta, car damage delta, and 4-wheel contact/bottom-out).
struct CollisionLandingEvent {
  bool fire_collision = false;
  bool collision_is_break = false;
  float collision_speed_mps = 0.0f;
  bool fire_landing = false;
  float landing_impact_mps = 0.0f;
  float landing_air_time_s = 0.0f;
};

struct Fm4CollisionLandingTracker {
  bool initialized = false;
  uint32_t prev_disturbed_coll = 0u;
  float prev_overall_damage = 0.0f;
  float prev_speed_mps = 0.0f;
  float air_time_s = 0.0f;
  uint32_t prev_contact_count = 4u;
  float cooldown_coll_s = 0.0f;
  float cooldown_land_s = 0.0f;

  void Reset() { *this = {}; }

  CollisionLandingEvent Update(uint32_t disturbed_coll, float overall_damage, float speed_mps,
                               uint32_t wheel_contact_count, float max_bottom_out, float dt_sec) {
    CollisionLandingEvent ev{};
    const float dt = std::clamp(dt_sec, 0.001f, 0.1f);
    cooldown_coll_s = std::max(0.0f, cooldown_coll_s - dt);
    cooldown_land_s = std::max(0.0f, cooldown_land_s - dt);
    if (!initialized) {
      initialized = true;
      prev_disturbed_coll = disturbed_coll;
      prev_overall_damage = overall_damage;
      prev_speed_mps = speed_mps;
      prev_contact_count = wheel_contact_count;
      return ev;
    }

    // 1. Smashable prop / Bowling pin break event from CWorldCollObjMan disturbed delta.
    if (disturbed_coll > prev_disturbed_coll && cooldown_coll_s <= 0.0f) {
      ev.fire_collision = true;
      ev.collision_is_break = true;
      ev.collision_speed_mps = std::clamp(speed_mps, 4.0f, 90.0f);
      cooldown_coll_s = 0.08f;
    } else if ((overall_damage - prev_overall_damage) > 0.015f && cooldown_coll_s <= 0.0f) {
      // 2. Chassis impact from verified CCarSubModel damage increase.
      ev.fire_collision = true;
      ev.collision_is_break = false;
      const float dv = std::fabs(prev_speed_mps - speed_mps);
      ev.collision_speed_mps = std::clamp(std::max(dv, speed_mps * 0.35f), 3.0f, 90.0f);
      cooldown_coll_s = 0.15f;
    }

    // 3. Airborne-to-landing impact from 4-wheel contact & bottom-out force.
    if (wheel_contact_count == 0u) {
      air_time_s = std::min(air_time_s + dt, 5.0f);
    } else {
      if ((prev_contact_count == 0u && air_time_s >= 0.15f) ||
          (max_bottom_out > 0.65f && air_time_s >= 0.05f)) {
        if (cooldown_land_s <= 0.0f) {
          ev.fire_landing = true;
          ev.landing_air_time_s = air_time_s;
          ev.landing_impact_mps = std::clamp(std::max(air_time_s * 9.81f, max_bottom_out * 6.0f),
                                             2.0f, 25.0f);
          cooldown_land_s = 0.25f;
        }
      }
      air_time_s = 0.0f;
    }

    prev_disturbed_coll = disturbed_coll;
    prev_overall_damage = overall_damage;
    prev_speed_mps = speed_mps;
    prev_contact_count = wheel_contact_count;
    return ev;
  }
};

}  // namespace crimson::native_audio::fm4_audio
