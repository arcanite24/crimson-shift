#pragma once

namespace crimson::stall {

// Called once per title frame. Starts the watchdog on first use; when no frame
// follows for crimson_stall_dump_seconds, logs every guest thread's registers
// and guest call stack once per stall. Creating logs/dump-threads triggers an
// immediate on-demand dump.
void NoteFrame();

}  // namespace crimson::stall
