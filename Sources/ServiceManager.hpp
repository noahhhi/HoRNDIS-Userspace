// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <string>

namespace horndis {

bool installLaunchDaemon(std::string& error);
bool uninstallLaunchDaemon(std::string& error);

} // namespace horndis
