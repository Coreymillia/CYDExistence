#pragma once
#include <Arduino.h>
#include "config.h"
#include "settings.h"

enum TriviaCategory : uint8_t {
    TRIVIA_SCIENCE = 0,
    TRIVIA_HISTORY,
    TRIVIA_GEOGRAPHY,
    TRIVIA_MATH,
    TRIVIA_WORDS,
    TRIVIA_CATEGORY_COUNT
};

struct TriviaState {
    bool haveQuestion = false;
    bool answered = false;
    uint8_t category = 0;
    int8_t answer = -1;    // 0..3 correct option
    int8_t selected = -1;  // -1 unanswered, 0..3 picked
    char question[121] = "";
    char opts[4][49] = {};
    char why[141] = "";
    uint16_t asked = 0;
    uint16_t correct = 0;
    uint16_t streak = 0;
    uint16_t bestStreak = 0;
    uint8_t lastCategory = 255;
    uint8_t sessionCategory = 0;
};

struct TriviaReply {
    bool ok = false;
    int httpCode = 0;
    String error;
};

const char* triviaCategoryName(uint8_t idx);
void triviaLoad(TriviaState& t);
void triviaSave(const TriviaState& t);
void triviaReset(TriviaState& t);
TriviaReply triviaGenerate(const Settings& s, TriviaState& t,
                           uint8_t category);
