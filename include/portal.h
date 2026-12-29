#pragma once
#include "settings.h"

// Starts the setup AP + captive web portal and serves until:
//   - Save: saves settings and restarts (does not return)
//   - Close AP: restarts (does not return)
//   - Skip AP / use demo mode: saves demo mode, closes the AP, returns true
bool portalRun(Settings& current);
