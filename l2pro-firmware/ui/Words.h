// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The three most frequent words (Bulgarian or English) that go on from what has been typed.
void suggestWords(const char* prefix, char out[3][32]);
bool knownWord(const char* word);                      // in small letters
