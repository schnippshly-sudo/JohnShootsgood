#pragma once

#include <string>

// T4 fastfiles are intentionally kept separate from the IW3 database loader.
// This first-stage reader validates and inspects a T4 zone without registering
// any of its assets in the CoD4 database.
bool DB_T4_ResolveInstallPath(std::string &installPath, std::string &error);
void T4_RegisterCommands();
