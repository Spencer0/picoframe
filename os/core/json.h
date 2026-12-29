// Reading JSON where it lies. Everything takes text that ends with a 0.
#pragma once
#include <stdint.h>

const char *json_blank(const char *s);                     // past any spaces
const char *json_after(const char *s);                     // past the value at s
const char *json_member(const char *s, const char *name);  // the value with that name in the object at s; 0 if it has none
int json_pair(const char **at, const char **name, const char **value); // the next of an object, from just after its {. 0 at the end
int json_text(const char *s, char *out, int size);         // the string at s, as plain letters. Returns its length
uint64_t json_number(const char *s);
