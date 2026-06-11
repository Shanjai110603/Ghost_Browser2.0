#include "SecurityUtils.h"
#include <sddl.h>
#include <aclapi.h>
#include <spdlog/spdlog.h>
#include <wil/resource.h>

namespace ghost::security {

ManagedSecurityAttributes::~ManagedSecurityAttributes() {
    if (dacl) {
        LocalFree(dacl);
    }
    if (app_package_sid) {
        FreeSid(app_package_sid);
    }
    if (user_sid) {
        LocalFree(user_sid);
    }
}

static bool GetCurrentUserSid(PSID* ppSid) {
    wil::unique_handle hToken;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        spdlog::error("SecurityUtils: OpenProcessToken failed: {}", GetLastError());
        return false;
    }
    DWORD length = 0;
    GetTokenInformation(hToken.get(), TokenUser, nullptr, 0, &length);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        spdlog::error("SecurityUtils: GetTokenInformation failed to get length: {}", GetLastError());
        return false;
    }
    PTOKEN_USER token_user = reinterpret_cast<PTOKEN_USER>(LocalAlloc(LPTR, length));
    if (!token_user) return false;
    if (!GetTokenInformation(hToken.get(), TokenUser, token_user, length, &length)) {
        spdlog::error("SecurityUtils: GetTokenInformation failed: {}", GetLastError());
        LocalFree(token_user);
        return false;
    }
    
    DWORD sidLen = GetLengthSid(token_user->User.Sid);
    PSID sidCopy = LocalAlloc(LPTR, sidLen);
    if (sidCopy) {
        CopySid(sidLen, sidCopy, token_user->User.Sid);
        *ppSid = sidCopy;
    }
    LocalFree(token_user);
    return *ppSid != nullptr;
}

std::unique_ptr<ManagedSecurityAttributes> BuildTwoAceDACL(
    DWORD permissions_user,
    DWORD permissions_appcontainer
) {
    auto managed = std::make_unique<ManagedSecurityAttributes>();

    if (!GetCurrentUserSid(&managed->user_sid)) {
        spdlog::error("SecurityUtils: Failed to get current user SID");
        return nullptr;
    }

    SID_IDENTIFIER_AUTHORITY app_package_authority = SECURITY_APP_PACKAGE_AUTHORITY;
    if (!AllocateAndInitializeSid(
            &app_package_authority,
            2,
            SECURITY_APP_PACKAGE_BASE_RID,
            SECURITY_BUILTIN_PACKAGE_ANY_PACKAGE,
            0, 0, 0, 0, 0, 0,
            &managed->app_package_sid)) {
        spdlog::error("SecurityUtils: AllocateAndInitializeSid failed: {}", GetLastError());
        return nullptr;
    }

    EXPLICIT_ACCESSW ea[2] = {};

    // ACE 0: current user
    ea[0].grfAccessPermissions = permissions_user;
    ea[0].grfAccessMode        = SET_ACCESS;
    ea[0].grfInheritance       = NO_INHERITANCE;
    ea[0].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[0].Trustee.TrusteeType  = TRUSTEE_IS_USER;
    ea[0].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(managed->user_sid);

    // ACE 1: ALL APPLICATION PACKAGES
    ea[1].grfAccessPermissions = permissions_appcontainer;
    ea[1].grfAccessMode        = SET_ACCESS;
    ea[1].grfInheritance       = NO_INHERITANCE;
    ea[1].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[1].Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea[1].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(managed->app_package_sid);

    DWORD res = SetEntriesInAclW(2, ea, nullptr, &managed->dacl);
    if (res != ERROR_SUCCESS) {
        spdlog::error("SecurityUtils: SetEntriesInAclW failed: {}", res);
        return nullptr;
    }

    if (!InitializeSecurityDescriptor(&managed->sd, SECURITY_DESCRIPTOR_REVISION)) {
        spdlog::error("SecurityUtils: InitializeSecurityDescriptor failed: {}", GetLastError());
        return nullptr;
    }

    if (!SetSecurityDescriptorDacl(&managed->sd, TRUE, managed->dacl, FALSE)) {
        spdlog::error("SecurityUtils: SetSecurityDescriptorDacl failed: {}", GetLastError());
        return nullptr;
    }

    managed->sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    managed->sa.lpSecurityDescriptor = &managed->sd;
    managed->sa.bInheritHandle = TRUE;

    return managed;
}

} // namespace ghost::security
