#include "NamespaceSandboxLinux.h"
#include <spdlog/spdlog.h>
namespace ghost { namespace isolation {
uint32_t NamespaceSandboxLinux::SpawnIsolatedRenderer(uint32_t tab_id, const ipc::SessionToken& token) {
    (void)token;
    spdlog::info("Namespace sandbox: creating for tab {:#x}", tab_id);
    // TODO: clone() with CLONE_NEWNS|CLONE_NEWNET|CLONE_NEWPID|CLONE_NEWIPC|CLONE_NEWUSER
    // TODO: Landlock LSM + seccomp-bpf per spec section 6.2
    return 0;
}
void NamespaceSandboxLinux::Cleanup(uint32_t tab_id) { (void)tab_id; }
}}