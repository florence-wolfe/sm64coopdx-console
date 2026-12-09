#pragma once
#define DLANG(_SECTION, _KEY) djui_language_get(#_SECTION, #_KEY)

bool djui_language_init(char* lang);
/* |description|Gets a language `key` from a `section`|descriptionEnd| */
char* djui_language_get(const char *section, const char *key);
char* djui_language_find_key(const char* section, const char* value);
void djui_language_replace(char* src, char* dst, int size, char key, char* value);
void djui_language_replace2(char* src, char* dst, int size, char key1, char* value1, char key2, char* value2);

#ifdef TARGET_N64
// The console's strings: the ones its code names, from lang/English.ini (n64/tools/djui_lang.py)
struct DjuiLanguageString {
    const char* section;
    const char* key;
    const char* value;
};
extern const struct DjuiLanguageString gDjuiLanguageStrings[];
extern const u32 gDjuiLanguageStringCount;
#endif
