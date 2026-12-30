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

// Persistent open conversation thread (stored in the "chat" NVS namespace).
bool chatThreadOpen();
bool chatThreadWaiting();
String chatThreadTopic();
String chatThreadContext();   // private-thought context line for open thread
void chatThreadMarkWaiting();
void chatClearAll();          // clear chat history + thread state

// Stores a local (non-Groq) conversation turn in the persistent chat history.
void chatAppendLocal(const String& userText, const String& reply);

// Sends one chat turn to Groq and appends both messages to history on success.
// The caller is responsible for reserving the daily request budget. Optional
// context describes a check-in question the user is replying to.
ChatReply chatSend(const Settings& s, const Memory& m, const String& userText,
                   const String& context = "");
