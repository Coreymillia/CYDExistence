#pragma once
#include "settings.h"

// Blocking: starts the setup AP + captive web portal and serves until the
// form is submitted, then restarts the device.
void portalRun(const Settings& current);
