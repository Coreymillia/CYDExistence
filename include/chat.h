#pragma once
#include <Arduino.h>
#include "settings.h"
#include "memory.h"

struct ChatReply {
    bool ok = false;
    String reply;
    int httpCode = 0;
    String error;
    int quotaLimit = -1;
    int quotaRemaining = -1;
};

// Persistent conversation history lives in NVS ("chat" namespace).
void chatLoad();

String chatLastReply();
String chatLastUser();
String chatPromptContext();  // optional context line for private thoughts

// Sends one chat turn to Groq and appends both messages to history on success.
// The caller is responsible for reserving the daily request budget.
ChatReply chatSend(const Settings& s, const Memory& m, const String& userText);
