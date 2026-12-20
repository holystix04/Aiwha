// the thread the game runs on.
#pragma once

namespace port {

// runs fn(arg) to its end on a new thread with the deep stack the engine's recursion needs. false when there is no thread.
bool RunOnGameThread(void (*fn)(void*), void* arg);

}
