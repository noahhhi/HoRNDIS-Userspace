// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <string>
#include <string_view>

namespace horndis {
// Root-only configuration. The data agent never receives preferences or SPI objects.
bool ensureNetworkService(std::string& bridgeName, std::string& error);
bool removeNetworkService(std::string& error);
bool refreshNetworkService(const std::string& bridgeName, std::string& error);
bool setNetworkServiceMember(const std::string& bridgeName, const std::string& member,
                             bool attached, std::string& error);
bool isBridgeName(const std::string& name);
enum class BridgeMembership { empty, attached, conflict, unavailable };
BridgeMembership runtimeMembership(const std::string& bridge, const std::string& member);
BridgeMembership parseBridgeMembership(std::string_view output, std::string_view member);
}
