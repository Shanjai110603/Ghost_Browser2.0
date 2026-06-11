#include "SeatbeltMac.h"
namespace ghost { namespace isolation {
uint32_t SeatbeltMac::SpawnIsolatedRenderer(uint32_t tab_id, const ipc::SessionToken& token) {
    (void)tab_id; (void)token;
    // TODO: macOS sandbox_init profiles (deferred)
    return 0;
}
void SeatbeltMac::Cleanup(uint32_t tab_id) { (void)tab_id; }
}}