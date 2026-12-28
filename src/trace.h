#pragma once

// per-frame player trace and scripted pad replay for testing.
// off unless the ini sets Trace=1. F8 starts / stops a recording (and the script, when TraceScript is set).
namespace trace {

void Init(bool enabled, const char* script);

// called once per call of the player input routine, before it runs (pl = the player)
void OnInput(int* pl);

} // namespace trace
