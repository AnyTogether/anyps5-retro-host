// SPDX-License-Identifier: GPL-2.0-or-later
// SPDX-FileCopyrightText: 2026 AnyPS5 Desktop contributors

#ifndef ANYPS5_RETRO_HOST_GAME_H_
#define ANYPS5_RETRO_HOST_GAME_H_

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "audio.h"
#include "gpu.h"
#include "json.h"
#include "performance.h"
#include "platform.h"
#include "ring.h"

struct retro_game_geometry;

namespace retro_host {

struct ResolutionLimit;

// What an OpenGL context lets a game's internal resolution reach: frames of at most 8192 x 8192
// (protocol.md "Frame ring") and no larger than the context's framebuffer, and, for a core whose
// targets the host judges, targets no larger than the context's largest texture, though never less
// than scale 1 (upstream PCSX2's GSGetMaxUpscaleMultiplier).
struct FrameLimit {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t texture = 0;
  // The side of the core's largest target at scale 1, or 0 when the host does not judge targets.
  uint32_t target = 0;
  uint32_t MaxScale() const { return target ? std::max<uint32_t>(texture / target, 1) : UINT32_MAX; }
};

// The console a game is for (protocol.md "start", console): PS1 on SwanStation, or, with the
// capability ps2, PS2 on LRPS2 (docs/ps2.md), or, with the capability ps3, PS3 on parallel-ps3
// (docs/ps3.md).
enum class Console { kPs1, kPs2, kPs3 };

// "ps1", "ps2" or "ps3", as protocol.md's start.console and status.console name the console.
const char* ConsoleName(Console console);

// How long a game of this console has to publish its first frame before it ends with didNotStart
// (protocol.md "Timeouts"): a minute, and for PS3 ten, since a PS3 game's first start installs the
// player's firmware and compiles the game's code before it draws (docs/ps3.md "Starting a game").
int64_t FirstFrameLimitMs(Console console);

// How a game in lockstep runs (protocol.md "lockstep"): one frame per step the launcher sends, a
// sync message every check frames with the hashes asked for, and, when paced, no faster than the
// core's frame rate.
struct LockstepConfig {
  uint32_t check = 1;
  bool paced = true;
  bool ram = true;
  bool video = true;
  bool state = true;
};

struct GameConfig {
  Console console = Console::kPs1;
  std::string core;
  std::string disc;
  std::string system;
  std::string saves;
  // Where save states may be written (protocol.md "start", states), or empty when the launcher gave
  // no folder.
  std::string states;
  std::vector<std::pair<std::string, std::string>> options;
  std::optional<unsigned> initial_disc;
  std::optional<LockstepConfig> lockstep;
  uint32_t epoch = 0;
};

struct PortInput {
  uint16_t buttons = 0;
  std::array<int16_t, 4> sticks{};
};

// One lockstep frame's input: how many controller ports have a controller in, counting from port
// 1, and their state. A port without a controller reads as none.
struct StepInput {
  unsigned connected = 1;
  std::array<PortInput, 2> ports{};
};

// What a lockstep frame left behind, as 64-bit FNV-1a hashes: the console's main RAM, the last
// picture published and the core's serialized state. An absent hash is one the core cannot give,
// or one the launcher did not ask for.
struct SyncPoint {
  uint64_t frame = 0;
  std::optional<uint64_t> ram;
  std::optional<uint64_t> video;
  std::optional<uint64_t> state;
};

// What became of a step (protocol.md "step"): queued, dropped because the game has ended, or
// refused because the game is not in lockstep, the frame is not the next one, or too many wait.
enum class StepResult { kTaken, kIgnored, kRefused };

// What became of a saveState or loadState (protocol.md "saveState and loadState"): done; no game
// to save or load, or none the game's thread got to in time; refused in a game that is in lockstep
// or was started in it; or one of the errors protocol.md names.
enum class StateResult {
  kDone,
  kNotRunning,
  kLockstep,
  kNoState,
  kBadState,
  kOtherCore,
  kOtherGame,
  kCoreRefused,
  kFileError,
};

struct StateOutcome {
  StateResult result = StateResult::kNotRunning;
  // The state file's size in bytes, and how long the host took, in microseconds.
  uint64_t bytes = 0;
  int64_t micros = 0;
};

// What a running game hands back to the host: frames to publish and rumble to forward. Called
// on the game's thread.
enum class FrameResult { kShown, kTooLarge, kNoMemory, kGpuFailed };

class GameEvents {
 public:
  virtual ~GameEvents() = default;
  // pixels are rows of width x 4 bytes in the ring's pixel format. A frame no ring can hold, or
  // one the host cannot make memory for, ends the game.
  virtual FrameResult OnFrame(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t epoch) = 0;
  virtual void OnRumble(unsigned port, uint16_t strong, uint16_t weak) = 0;
  virtual void OnSync(const SyncPoint& point) = 0;
};

// One loaded game: a libretro core running on its own thread (protocol.md "Methods").
class Game {
 public:
  Game(GameConfig config, PixelFormat format, GameEvents& events, AudioOutput& audio);
  ~Game();

  // Starts the game's thread, once the reply to start has been sent, so no frame of this game
  // reaches the launcher before its epoch does. The thread opens the core and the disc; when it
  // cannot, the game ends with errorCode core or disc.
  void Begin();

  Json Status() const;
  void Pause(bool paused);
  bool SetConnectedPorts(unsigned count);
  bool ChangeDisc(unsigned index);
  bool SetOption(const std::string& key, const std::string& value);
  void SetInput(unsigned port, const PortInput& input);

  // Puts a running game in lockstep, or changes how it runs there; the frame count starts at 0
  // when it enters. Both this and LeaveLockstep wait for the frame being run to end, so no frame
  // straddles the change. Returns the frame the next step is for, or nothing for a PS2 game, when
  // it has ended or when its frame did not end within 4 seconds.
  std::optional<uint64_t> Lockstep(const LockstepConfig& config);
  // Leaves lockstep and drops the steps not yet run; false when the game has ended or its frame
  // did not end within 4 seconds.
  bool LeaveLockstep();
  // Queues the input for one lockstep frame.
  StepResult Step(uint64_t frame, const StepInput& input);

  // The state file of slot 0 to 7 in the states folder, or empty when the game has none.
  std::string StatePath(unsigned slot) const;
  // Whether path may name a state file of this game: a .state file directly in its states folder,
  // whose name on Windows names no stream and no device (IsWindowsFileName).
  bool IsStatePath(const std::string& path) const;
  // Saves the core's state to path, or loads it from there, between two frames (also while the
  // game is paused). Both are refused in a game that is in lockstep or was started in it, whose
  // memory card is not the player's. Both end, file included, within 4.5 seconds of the call. A save
  // waits at most 4 seconds for the game's thread. A load reads its file within 3 seconds, or is a
  // fileError without touching the game, and the game's thread begins it only within 3.5 seconds,
  // so the core has at least a second; one it began but did not finish by 4.5 seconds ends the game
  // with errorCode other. A file not written by then is a fileError, as is a call made while a late
  // file work has not finished.
  StateOutcome SaveState(const std::string& path);
  StateOutcome LoadState(const std::string& path);

  // Asks the game to end. Ended() turns true once the core is unloaded.
  void Stop();
  bool Ended() const;
  // Whether the game's thread has unloaded the core and returned.
  bool Finished() const;

  // Ends the game with this error and code, as a game limit does (protocol.md "Timeouts").
  void Fail(const std::string& error, const std::string& code);

  // Joins the game's thread if it finishes within timeout_ms; false when it has not (a core that
  // is stuck in retro_run never does). A game whose thread has not finished must not be
  // destroyed: the destructor joins it.
  bool Join(int64_t timeout_ms);

  // Milliseconds of running, not paused, time since the core's last frame (or since start,
  // before the first one), and whether the first frame has been published.
  int64_t QuietMs() const;
  bool Ready() const;
  Console GameConsole() const { return config_.console; }

  // Called by the libretro callbacks; public only for them.
  bool Environment(unsigned command, void* data);
  void Video(const void* data, unsigned width, unsigned height, size_t pitch);
  size_t AudioBatch(const int16_t* samples, size_t frames);
  int16_t InputState(unsigned port, unsigned device, unsigned index, unsigned id);
  void Log(int level, const char* text);
  bool Rumble(unsigned port, int effect, uint16_t strength);
  uintptr_t CurrentFramebuffer() const;
  void* ProcAddress(const char* name) const;

 private:
  struct Option {
    // The key as the core gives it, byte for byte, for the core's own calls.
    std::string key;
    // The key as status sends it (ValidUtf8 of key), by which the launcher names the option.
    std::string name;
    std::string title;
    std::vector<std::string> values;
    std::vector<std::string> labels;
    size_t selected = 0;
    std::string active;
    bool visible = true;
    // Applied only when the game starts again; libretro cores mark these with "(Restart)" at the
    // end of the option's text.
    bool restart = false;
    // Kept at its default and not listed in status (see kFixedOptions).
    bool fixed = false;
    // The core has asked for this option's value at least once.
    bool read = false;
  };
  struct Disc {
    std::vector<std::string> labels;
    std::vector<std::string> paths;
    std::optional<unsigned> inserted;
    std::string played;
    bool busy = false;
    bool failed = false;
  };

  void Run();
  void RunGame();
  bool LoadCore(std::string& error);
  // Takes the core's newest retro_system_av_info timing and retro_get_region for status.timing and
  // the audio output, and returns how long a paced frame lasts. On the game's thread, between frames.
  std::chrono::duration<double> ApplyTiming();
  // Hands the frame in converted_ to the host.
  void Publish(uint32_t width, uint32_t height);
  // Tells the core its OpenGL context is going away, then releases it.
  void DropGpu();
  // Takes the core's aspect ratio, or base_width / base_height when it gives none (libretro).
  void SetAspect(const ::retro_game_geometry& geometry);
  void Finish(const std::string& error, const std::string& code);
  void ApplyPendingWork();
  // Writes memory card 1 when it changed since the last write, or always; false when it could
  // not be written. A card file the host could not read is never written over, and a game started
  // in lockstep, whose card was never read from the file, never writes it.
  bool SaveCard(bool always = false);
  std::string ResolutionError() const;
  // Offers only the internal resolutions whose frames fit the ring and the GPU's framebuffer, given
  // the core's largest geometry now, and moves a value that does not fit to the largest one that
  // does. When the value the core drew at is not offered, the core is given the selected one
  // instead, and the largest geometry at it is returned; otherwise std::nullopt, as the core's
  // geometry fits. Called with mutex_ held, on the game's thread, with gpu_ made.
  std::optional<std::pair<uint32_t, uint32_t>> LimitResolution(uint32_t max_width, uint32_t max_height);
  // A PS2 game's internal resolution, which LRPS2 applies only in retro_load_game, before it asks for
  // its OpenGL context (docs/host.md "Resolution limits"). Before the game loads, the host makes the
  // context LRPS2 asks for (gpu_, early_gpu_) unless the core already holds one, offers only the
  // scales whose largest geometry, 640 x 512 times the scale, fits that context, and gives the core
  // the largest of them when the value asked for does not. On the game's thread, before
  // retro_load_game.
  void LimitPs2ResolutionBeforeLoad();
  // Once LRPS2 has loaded and reported its largest geometry, judges the value it loaded with against
  // the context it draws in; false, with resolution_refused_ saying why, when it does not fit and the
  // game must not draw. Called with mutex_ held, on the game's thread, with gpu_ made.
  bool Ps2ResolutionFits(uint32_t max_width, uint32_t max_height);
  // Narrows option to the values limit offers and moves it to limit's selected value; when that is
  // not the value asked for, resolution_refused_ says why, and that the game uses the new value now
  // or, for next_start, when it starts again.
  void ApplyResolutionLimit(Option& option, const ResolutionLimit& limit, const FrameLimit& frame, bool next_start);
  std::string CardPath() const;
  void RefreshDiscs();
  template <typename T>
  T Get(const char* name) const {
    return reinterpret_cast<T>(library_.Symbol(name));
  }

  GameConfig config_;
  PixelFormat format_;
  GameEvents& events_;
  AudioOutput& audio_;
  // Closed by the game's thread (thread_) once the thread it ran the core on has ended: that thread
  // must end with the core still loaded, since the system runs the core's thread-local destructors
  // as it ends (Windows' fiber-local storage callbacks, pthread key destructors), and the control
  // thread does not wait for the unload. A thread that unloaded the core and then ended crashed in
  // parallel-ps3's callback (docs/host.md, the Game thread).
  Library library_;
  std::thread thread_;

  mutable std::mutex mutex_;
  std::mutex join_mutex_;
  std::condition_variable finished_signal_;
  bool ready_ = false;
  bool ended_ = false;
  bool finished_ = false;
  std::string error_;
  std::string error_code_;
  // The core's retro_get_system_info names (protocol.md "status", core), once it is loaded.
  std::optional<std::pair<std::string, std::string>> core_identity_;
  // The frame rate the game is paced to and the core's region (protocol.md "status", timing), once
  // the core has loaded the game.
  struct Timing {
    double fps = 60.0;
    std::string region;
  };
  std::optional<Timing> timing_;
  double aspect_ = 4.0 / 3.0;
  std::vector<Option> options_;
  bool options_changed_ = false;
  // Why the internal resolution asked for is not used, while the game uses another.
  std::string resolution_refused_;
  // The game runs without an OpenGL context, so the core draws in software.
  bool software_ = false;
  // How the game kept up lately (protocol.md "status", performance), from the frames the game's
  // thread runs on its own; and whether the frame being run handed over a picture, which only
  // the game's thread reads and writes.
  PerformanceWindow performance_;
  bool pictured_ = false;
  // Starts performance_ again, from now. Takes mutex_.
  void ResetPerformance();
  // The OpenGL context the core draws in, once it draws in one (protocol.md "status", gpu): its
  // GL_RENDERER, GL_VENDOR and GL_MAX_TEXTURE_SIZE. It stays once the game has ended.
  struct GpuIdentity {
    std::string renderer;
    std::string vendor;
    uint32_t max_texture = 0;
  };
  std::optional<GpuIdentity> gpu_identity_;
  Disc disc_;
  unsigned connected_ports_ = 1;
  bool ports_changed_ = false;
  std::optional<unsigned> disc_request_;
  std::array<PortInput, 2> input_{};
  std::array<std::array<uint16_t, 2>, 2> rumble_{};

  std::atomic<bool> stop_{false};
  std::atomic<bool> paused_{false};
  std::atomic<int64_t> quiet_since_{0};
  std::atomic<int64_t> paused_at_{-1};

  int core_pixel_format_ = 0;
  double fps_ = 60.0;
  double sample_rate_ = 0.0;
  bool timing_changed_ = false;
  std::vector<uint8_t> converted_;
  FrameResult frame_failure_ = FrameResult::kShown;
  // The core's OpenGL context (RETRO_ENVIRONMENT_SET_HW_RENDER), used on the game's thread.
  std::unique_ptr<Gpu> gpu_;
  // gpu_ was made before retro_load_game for a PS2 game's internal resolution and the core has not
  // asked for it yet; RETRO_ENVIRONMENT_SET_HW_RENDER hands it over when the core asks for the same
  // kind of context, and it is dropped when the core asks for none.
  bool early_gpu_ = false;
  std::atomic<bool> hardware_{false};
  void (*hw_context_reset_)() = nullptr;
  void (*hw_context_destroy_)() = nullptr;
  bool hw_depth_ = false;
  bool hw_stencil_ = false;
  bool hw_bottom_left_ = false;
  bool published_ = false;
  // Memory card 1's file is there but could not be read as a card, so it is never written over
  // (status.cardUnreadable).
  std::atomic<bool> card_unreadable_{false};
  bool (*update_display_)() = nullptr;
  bool display_refresh_ = false;
  mutable std::mutex pause_mutex_;
  // What SwanStation's log said, written by the log callback, which SwanStation may call from its
  // own threads: which BIOS it found in the system folder (without that it boots its built-in
  // OpenBIOS, unless it loaded the BIOS file its options name for the console region), the
  // console region (under mutex_), and that it could not open the disc and boots the BIOS with no
  // disc instead.
  std::atomic<bool> bios_found_{false};
  std::string console_region_;
  std::atomic<bool> disc_missing_{false};
  void LogPs1(std::string_view message);
  bool UsesBios() const;
  // LRPS2 said it found no PS2 BIOS in its folder of the system directory (docs/ps2.md "The
  // BIOS"). It may log from threads of its own.
  std::atomic<bool> ps2_bios_missing_{false};
  // parallel-ps3 said the game cannot boot without the PS3's firmware, none being installed in its
  // folder of the system directory (docs/ps3.md "The firmware").
  std::atomic<bool> ps3_firmware_missing_{false};
  // parallel-ps3 said the installed firmware is older than the game needs.
  std::atomic<bool> ps3_firmware_old_{false};
  // The libretro device a controller port with a controller in is given.
  unsigned PadDevice() const;
  std::string card_;
  struct DiscControl;
  std::unique_ptr<DiscControl> disc_control_;

  // Lockstep (protocol.md "lockstep"). lockstep_, steps_ and next_frame_ are guarded by mutex_;
  // step_signal_ wakes the game's thread for a step.
  struct NextStep {
    bool lockstep = false;
    bool paced = true;
    uint64_t frame = 0;
    std::optional<StepInput> input;
  };
  // In lockstep, takes the next step when one is queued, waiting at most wait_ms for it.
  NextStep TakeStep(int64_t wait_ms);
  // Hashes what lockstep frame frame left behind and hands it to the host when a check is due.
  void FinishStep(uint64_t frame);
  // The core's serialized state, in a buffer of retro_serialize_size bytes that starts zeroed, or
  // nothing when the core cannot serialize now. The first serialized_used_ bytes hold every byte
  // that is not zero: a state fills only part of the size the core asks for, and clearing and
  // hashing the zeros after it a byte at a time cost more than the state (hash.h).
  const std::string* Serialize();
  std::string serialized_;
  size_t serialized_used_ = 0;
  // True while the game's thread runs a frame (see Lockstep and LeaveLockstep). Calls waiting for
  // the frame to end count themselves in fence_waiters_, and no frame starts while one waits.
  // Both are guarded by mutex_; fence_signal_ is notified when a frame ends.
  bool in_frame_ = false;
  int fence_waiters_ = 0;
  std::condition_variable fence_signal_;
  void EndFrame();
  // With lock holding mutex_: waits up to 4 seconds for the frame being run to end; true when it
  // has, and then no frame starts until lock is released.
  bool AwaitFrameEnd(std::unique_lock<std::mutex>& lock);
  std::condition_variable step_signal_;
  std::optional<LockstepConfig> lockstep_;
  std::deque<StepInput> steps_;
  uint64_t next_frame_ = 0;
  // The step being run, read by InputState on the game's thread.
  std::optional<StepInput> step_input_;
  // The savestate context the core is told about while the host serializes it.
  int savestate_context_ = 0;
  // A saveState or loadState for the game's thread (state_work_, guarded by mutex_; state_signal_
  // is notified when one is taken, when it is done and when the game ends). The game's thread takes
  // it only before take_by, and a load has begun once the core is given it, which also happens only
  // before take_by, however long getting it ready took. A save hands back the bytes of the core's state that can be other than
  // zero, and the full size the core gave; a load hands over the state file, whose core state starts
  // at offset and is given to the core at size, the size it was saved at.
  struct StateWork {
    bool load = false;
    bool taken = false;
    bool begun = false;
    bool done = false;
    std::chrono::steady_clock::time_point take_by;
    StateResult result = StateResult::kDone;
    std::string data;
    size_t offset = 0;
    size_t size = 0;
  };
  std::shared_ptr<StateWork> state_work_;
  std::condition_variable state_signal_;
  // Runs the waiting saveState or loadState, if there is one, on the game's thread between frames;
  // true when there was one, so the frame pacing starts again from now rather than catching up.
  bool RunStateWork();
  // Gives a load's state to the core on the game's thread: badState when it is larger than the
  // core's retro_serialize_size, so no junk header makes the host allocate more than the core uses,
  // and kNotRunning, without calling retro_unserialize, when getting it ready took past take_by.
  StateResult UnserializeState(StateWork& work);
  // Hands work to the game's thread and waits for it; false when the game ended first, or its thread
  // did not take it by its take_by or finish it by deadline.
  bool AwaitStateWork(const std::shared_ptr<StateWork>& work, std::chrono::steady_clock::time_point deadline);
  // The outcome a saveState or loadState ends with before it starts: the game has ended, is in
  // lockstep or was started in it, has not shown its first frame, or a late state file work has not
  // finished; nothing when it may go on.
  std::optional<StateOutcome> RefuseState() const;
  // The header protocol.md "saveState and loadState" gives a state file of this game, for a core
  // state of size bytes of which stored are kept, with its checksum field zero; nothing when a core
  // name or build identity is longer than the header can hold.
  std::optional<std::string> StateHeader(uint64_t size, uint64_t stored) const;

  // The size of the last picture published, whose pixels converted_ holds until the next one, and
  // its sync hash once a check has needed it. A picture published outside lockstep is hashed too
  // when the first check after it comes, and one that no check needs is never hashed.
  std::optional<std::pair<uint32_t, uint32_t>> picture_;
  std::optional<uint64_t> video_hash_;
  // The sync hash of the last picture published, or nothing before the first one.
  std::optional<uint64_t> VideoHash();
};

}  // namespace retro_host

#endif  // ANYPS5_RETRO_HOST_GAME_H_
