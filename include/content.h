#pragma once
#include <Arduino.h>
#include "config.h"

struct ContentItem {
    uint8_t kind = CONTENT_CHATBOT;
    String title;
    String text;
    String author;
    String authorInfo;
    String url;
};

const char* contentSourceName(uint8_t idx);
uint8_t contentSourceCount();
// Resolves CHATBOT/WIKI/JOKES/QUOTES/MIX to an actual fetchable kind.
uint8_t contentResolveSource(uint8_t configured);
// Fetch one random item for CONTENT_WIKI / CONTENT_JOKES / CONTENT_QUOTES.
bool contentFetch(uint8_t source, ContentItem& item, String& error);
// Formats the fetched item as bounded source facts for the Groq prompt.
String contentPromptBlock(const ContentItem& item);
