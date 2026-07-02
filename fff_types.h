#pragma once

#include <furi.h>
#include <storage/storage.h>

#define FFF_APP_NAME "Flipper File Favorites"
#define FFF_CONFIG_DIR EXT_PATH("apps_data/flipper_file_favorites")
#define FFF_CONFIG_PATH FFF_CONFIG_DIR "/favorites.cfg"
#define FFF_BACKUP_PATH FFF_CONFIG_DIR "/favorites.backup.cfg"
#define FFF_QFLIPPER_BACKUP_DIR INT_PATH("flipper_file_favorites")
#define FFF_QFLIPPER_BACKUP_PATH FFF_QFLIPPER_BACKUP_DIR "/favorites.cfg"
#define FFF_QFLIPPER_BACKUP_TEMP_PATH FFF_QFLIPPER_BACKUP_DIR "/favorites.tmp"

#define FFF_MAX_FILES 128
#define FFF_MAX_PATH 256
#define FFF_MAX_NAME 64
#define FFF_MAX_LAUNCHER_ID 32
#define FFF_CUSTOM_CATEGORIES 4
#define FFF_MAX_CATEGORY_NAME 24
#define FFF_MAX_WATCHED_FOLDERS 8
#define FFF_RECENT_LIMIT 20
#define FFF_MAX_VISIBLE_ROWS 5
#define FFF_FOLDER_SCAN_DEPTH 8

#define FFF_CONFIG_MAGIC "FFF2"

typedef enum {
    FffCategoryAll = 0,
    FffCategoryFavorites,
    FffCategoryRecent,
    FffCategorySubGhz,
    FffCategoryNfc,
    FffCategoryRfid,
    FffCategoryInfrared,
    FffCategoryIButton,
    FffCategoryBadKb,
    FffCategoryU2f,
    FffCategoryJavaScript,
    FffCategoryApps,
    FffCategoryOther,
    FffCategoryCustom1,
    FffCategoryCustom2,
    FffCategoryCustom3,
    FffCategoryCustom4,
    FffCategoryCount,
} FffCategory;

typedef enum {
    FffSortManual = 0,
    FffSortNameAsc,
    FffSortNameDesc,
    FffSortAddedNewest,
    FffSortLastOpened,
    FffSortType,
    FffSortCount,
} FffSortMode;

typedef struct {
    char path[FFF_MAX_PATH];
    char name[FFF_MAX_NAME];
    char launcher_id[FFF_MAX_LAUNCHER_ID];
    FffCategory category;
    bool favorite;
    bool missing;
    uint32_t added_at;
    uint32_t last_opened_at;
    uint32_t manual_order;
} FffEntry;

typedef struct {
    FffEntry entries[FFF_MAX_FILES];
    size_t count;
    char custom_names[FFF_CUSTOM_CATEGORIES][FFF_MAX_CATEGORY_NAME];
    char watched_folders[FFF_MAX_WATCHED_FOLDERS][FFF_MAX_PATH];
    size_t watched_folder_count;
    FffSortMode sort_modes[FffCategoryCount];
    bool confirm_risky;
    bool recursive_folder_import;
} FffDatabase;

const char* fff_category_default_name(FffCategory category);
const char* fff_sort_mode_name(FffSortMode mode);
const char* fff_category_name(const FffDatabase* db, FffCategory category);
FffCategory fff_detect_category(const char* path);
const char* fff_launcher_for_entry(const FffEntry* entry);
bool fff_category_is_risky(FffCategory category);
void fff_basename(const char* path, char* out, size_t out_size);
const char* fff_extension(const char* path);
int fff_ascii_casecmp(const char* a, const char* b);
