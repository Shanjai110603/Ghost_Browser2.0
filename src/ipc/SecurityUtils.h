#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <memory>

namespace ghost::security {

struct ManagedSecurityAttributes {
    SECURITY_ATTRIBUTES sa{};
    SECURITY_DESCRIPTOR sd{};
    PACL dacl = nullptr;
    PSID user_sid = nullptr;
    PSID app_package_sid = nullptr;

    ~ManagedSecurityAttributes();
};

std::unique_ptr<ManagedSecurityAttributes> BuildTwoAceDACL(
    DWORD permissions_user,
    DWORD permissions_appcontainer
);

} // namespace ghost::security
