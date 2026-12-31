#include <std_include.hpp>

#include "firewall.hpp"

#include <utils/nt.hpp>

#include <netfw.h>

namespace firewall {
namespace {
bool same_path(const BSTR application, const std::wstring &path) {
  return application && _wcsicmp(application, path.c_str()) == 0;
}

bool rule_blocks(INetFwRule *rule, const std::wstring &path,
                 const long profiles) {
  CComBSTR application;
  VARIANT_BOOL enabled = VARIANT_FALSE;
  NET_FW_RULE_DIRECTION direction{};
  NET_FW_ACTION action{};
  long protocol = 0;
  long rule_profiles = 0;
  return SUCCEEDED(rule->get_ApplicationName(&application)) &&
         same_path(application, path) &&
         SUCCEEDED(rule->get_Enabled(&enabled)) && enabled == VARIANT_TRUE &&
         SUCCEEDED(rule->get_Direction(&direction)) &&
         direction == NET_FW_RULE_DIR_IN &&
         SUCCEEDED(rule->get_Action(&action)) &&
         action == NET_FW_ACTION_BLOCK &&
         SUCCEEDED(rule->get_Protocol(&protocol)) &&
         (protocol == NET_FW_IP_PROTOCOL_UDP ||
          protocol == NET_FW_IP_PROTOCOL_ANY) &&
         SUCCEEDED(rule->get_Profiles(&rule_profiles)) &&
         (rule_profiles & profiles) != 0;
}

bool check(const std::wstring &path) {
  CComPtr<INetFwPolicy2> policy;
  if (FAILED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy))))
    return false;

  long profiles = 0;
  if (FAILED(policy->get_CurrentProfileTypes(&profiles)) || !profiles)
    return false;

  bool enabled_anywhere = false;
  for (const NET_FW_PROFILE_TYPE2 profile :
       {NET_FW_PROFILE2_DOMAIN, NET_FW_PROFILE2_PRIVATE,
        NET_FW_PROFILE2_PUBLIC}) {
    VARIANT_BOOL enabled = VARIANT_FALSE;
    if ((profiles & profile) &&
        SUCCEEDED(policy->get_FirewallEnabled(profile, &enabled)) &&
        enabled == VARIANT_TRUE)
      enabled_anywhere = true;
  }
  if (!enabled_anywhere)
    return false;

  CComPtr<INetFwRules> rules;
  CComPtr<IUnknown> unknown;
  CComPtr<IEnumVARIANT> items;
  if (FAILED(policy->get_Rules(&rules)) ||
      FAILED(rules->get__NewEnum(&unknown)) ||
      FAILED(unknown->QueryInterface(IID_PPV_ARGS(&items))))
    return false;

  CComVariant item;
  ULONG fetched = 0;
  while (items->Next(1, &item, &fetched) == S_OK && fetched == 1) {
    CComPtr<INetFwRule> rule;
    if (item.vt == VT_DISPATCH && item.pdispVal &&
        SUCCEEDED(item.pdispVal->QueryInterface(IID_PPV_ARGS(&rule))) &&
        rule_blocks(rule, path, profiles))
      return true;
    item.Clear();
  }
  return false;
}
} // namespace

bool blocks_this_game() {
  const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const bool blocked = check(utils::nt::library().get_path().wstring());
  if (SUCCEEDED(initialized))
    CoUninitialize();
  return blocked;
}
} // namespace firewall
