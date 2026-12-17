// MBAAWKA — a small journal of the plugin's life in the host (opened, prepared, window shown...)
// and, on Windows, of any crash inside the process: exception code, module, and the MBAAWKA code
// addresses found on the crashing thread's stack. When a host closes unexpectedly, the last lines
// of the journal say exactly what happened.
// File: <user application data>/Diagnostic Music/MBAAWKA/journal.txt (kept under 256 KB).
#pragma once

namespace mbaawka::journal {

// adds one line (printf-style, ASCII); safe from any thread, never throws, never allocates on the heap
void note(const char* format, ...);

// installs the crash watcher (Windows) once per process; removed automatically when the plugin unloads
void start();

} // namespace mbaawka::journal
