#define STRING_TABLE_ENTRIES \
    X(STR_BORDER,   "========================") \
    X(STR_DOWNLOAD, "Download Mode") \
    X(STR_SINGLE,   "Single Loop") \
    X(STR_PACK,     "Pack Loop") \
    X(STR_NEXT,     "Next GIF") \
    X(STR_PREV,     "Prev GIF")

enum {
#define X(name, str) name,
    STRING_TABLE_ENTRIES
#undef X
    STR_COUNT
};
const char const * const volatile STRING_TABLE[STR_COUNT]={
#define X(name, str) str,
    STRING_TABLE_ENTRIES
#undef X
};