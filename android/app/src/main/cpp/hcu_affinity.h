#pragma once

#include <string>

namespace hcu::affinity {

// Detect CPU frequency clusters and pin the process default mask to the middle
// performance cluster (e.g. cpus 3-6 on Snapdragon 8 Gen 2), keeping worker and
// render threads off the efficiency cores while reserving the prime core (X3)
// for the guest main thread.
// Override via HCU_AFFINITY=0|all|<hex_mask>.
std::string PinProcessToMiddleCores();

// Pin the calling thread to the efficiency/little cluster (e.g. cpus 0-2) and
// lower its scheduling priority (nice +10).
void PinCurrentThreadToLittleCores(const char* tag);

// Start a lightweight supervisor thread (running on the little cores) that:
//  1) Moves the busiest guest "Main Thread" to the prime core (X3, cpu7)
//     (override via HCU_MAIN_PRIME=0|1|2; default 1 under HCU_RENUT, 2 otherwise).
//  2) Periodically moves non-critical auxiliary threads (audio/background) to
//     the little cores (override via HCU_AUX_LITTLE=0|1; default 1).
void StartAffinitySupervisor();

}  // namespace hcu::affinity

