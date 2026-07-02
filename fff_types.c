#include "fff_types.h"

#include <ctype.h>
#include <string.h>

static bool fff_ends_with_ci(const char* value, const char* suffix) {
    if(!value || !suffix) return false;
    size_t value_len = strlen(value);
    size_t suffix_len = strlen(suffix);
    if(suffix_len > value_len) return false;
    return fff_ascii_casecmp(value + value_len - suffix_len, suffix) == 0;
}

static bool fff_contains_ci(const char* value, const char* needle) {
    if(!value || !needle || !needle[0]) return false;
    const size_t needle_len = strlen(needle);
    for(const char* cursor = value; *cursor; cursor++) {
        size_t i = 0;
        while(i < needle_len && cursor[i] &&
              tolower((unsigned char)cursor[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if(i == needle_len) return true;
    }
    return false;
}

int fff_ascii_casecmp(const char* a, const char* b) {
    if(a == b) return 0;
    if(!a) return -1;
    if(!b) return 1;
    while(*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if(ca != cb) return ca - cb;
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

const char* fff_category_default_name(FffCategory category) {
    switch(category) {
    case FffCategoryAll:
        return "All Files";
    case FffCategoryFavorites:
        return "Favorites";
    case FffCategoryRecent:
        return "Recently used";
    case FffCategorySubGhz:
        return "Sub-GHz";
    case FffCategoryNfc:
        return "NFC";
    case FffCategoryRfid:
        return "125 kHz RFID";
    case FffCategoryInfrared:
        return "Infrared";
    case FffCategoryIButton:
        return "iButton";
    case FffCategoryBadKb:
        return "Bad KB";
    case FffCategoryU2f:
        return "U2F";
    case FffCategoryJavaScript:
        return "JavaScript";
    case FffCategoryApps:
        return "Apps";
    case FffCategoryOther:
        return "Other files";
    case FffCategoryCustom1:
        return "Custom 1";
    case FffCategoryCustom2:
        return "Custom 2";
    case FffCategoryCustom3:
        return "Custom 3";
    case FffCategoryCustom4:
        return "Custom 4";
    default:
        return "Unknown";
    }
}

const char* fff_category_name(const FffDatabase* db, FffCategory category) {
    if(db && category >= FffCategoryCustom1 && category <= FffCategoryCustom4) {
        size_t index = (size_t)(category - FffCategoryCustom1);
        if(db->custom_names[index][0]) return db->custom_names[index];
    }
    return fff_category_default_name(category);
}

const char* fff_sort_mode_name(FffSortMode mode) {
    switch(mode) {
    case FffSortManual:
        return "Manual";
    case FffSortNameAsc:
        return "Name A-Z";
    case FffSortNameDesc:
        return "Name Z-A";
    case FffSortAddedNewest:
        return "Newest added";
    case FffSortLastOpened:
        return "Last opened";
    case FffSortType:
        return "File type";
    default:
        return "Manual";
    }
}

void fff_basename(const char* path, char* out, size_t out_size) {
    if(!out || out_size == 0) return;
    out[0] = '\0';
    if(!path) return;
    const char* slash = strrchr(path, '/');
    const char* name = slash ? slash + 1 : path;
    strlcpy(out, name, out_size);
}

const char* fff_extension(const char* path) {
    if(!path) return "";
    const char* slash = strrchr(path, '/');
    const char* dot = strrchr(path, '.');
    if(!dot || (slash && dot < slash)) return "";
    return dot;
}

FffCategory fff_detect_category(const char* path) {
    if(!path) return FffCategoryOther;

    if(fff_ends_with_ci(path, ".sub")) return FffCategorySubGhz;
    if(fff_ends_with_ci(path, ".nfc")) return FffCategoryNfc;
    if(fff_ends_with_ci(path, ".rfid")) return FffCategoryRfid;
    if(fff_ends_with_ci(path, ".ir")) return FffCategoryInfrared;
    if(fff_ends_with_ci(path, ".ibtn")) return FffCategoryIButton;
    if(fff_ends_with_ci(path, ".fap")) return FffCategoryApps;
    if(fff_ends_with_ci(path, ".js")) return FffCategoryJavaScript;

    if(fff_contains_ci(path, "/badusb/") || fff_contains_ci(path, "/bad_kb/") ||
       fff_contains_ci(path, "/badkb/")) {
        return FffCategoryBadKb;
    }
    if(fff_contains_ci(path, "/u2f/")) return FffCategoryU2f;

    return FffCategoryOther;
}

const char* fff_launcher_for_entry(const FffEntry* entry) {
    if(!entry) return NULL;
    if(entry->launcher_id[0]) return entry->launcher_id;
    FffCategory launch_category = entry->category;
    if(launch_category >= FffCategoryCustom1 || launch_category == FffCategoryOther) {
        launch_category = fff_detect_category(entry->path);
    }
    switch(launch_category) {
    case FffCategorySubGhz:
        return "subghz";
    case FffCategoryNfc:
        return "nfc";
    case FffCategoryRfid:
        return "lfrfid";
    case FffCategoryInfrared:
        return "infrared";
    case FffCategoryIButton:
        return "ibutton";
    case FffCategoryBadKb:
        return "bad_kb";
    case FffCategoryU2f:
        return "u2f";
    case FffCategoryJavaScript:
        return "js_app";
    case FffCategoryApps:
        return "Apps";
    default:
        return NULL;
    }
}

bool fff_category_is_risky(FffCategory category) {
    return category == FffCategorySubGhz || category == FffCategoryBadKb;
}
