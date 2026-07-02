#include "fff_storage.h"

#include <storage/storage.h>
#include <furi_hal_rtc.h>
#include <string.h>
#include <stdlib.h>

static void fff_sanitize_field(char* value) {
    if(!value) return;
    for(char* cursor = value; *cursor; cursor++) {
        if(*cursor == '\t' || *cursor == '\r' || *cursor == '\n') *cursor = ' ';
    }
}

void fff_database_init(FffDatabase* db) {
    furi_check(db);
    memset(db, 0, sizeof(FffDatabase));
    db->confirm_risky = true;
    db->recursive_folder_import = true;
    for(size_t i = 0; i < FFF_CUSTOM_CATEGORIES; i++) {
        snprintf(db->custom_names[i], FFF_MAX_CATEGORY_NAME, "Custom %u", (unsigned)(i + 1));
    }
    for(size_t i = 0; i < FffCategoryCount; i++) {
        db->sort_modes[i] = FffSortManual;
    }
    db->sort_modes[FffCategoryRecent] = FffSortLastOpened;
}

static bool fff_write_all(File* file, const char* text) {
    size_t len = strlen(text);
    return storage_file_write(file, text, len) == len;
}

bool fff_database_save(Storage* storage, const FffDatabase* db) {
    furi_check(storage);
    furi_check(db);

    storage_simply_mkdir(storage, FFF_CONFIG_DIR);
    File* file = storage_file_alloc(storage);
    bool ok = storage_file_open(file, FFF_CONFIG_PATH, FSAM_WRITE, FSOM_CREATE_ALWAYS);
    if(!ok) {
        storage_file_close(file);
        storage_file_free(file);
        return false;
    }

    char line[FFF_MAX_PATH + FFF_MAX_NAME + FFF_MAX_LAUNCHER_ID + 128];
    ok &= fff_write_all(file, FFF_CONFIG_MAGIC "\n");
    snprintf(
        line,
        sizeof(line),
        "SET\t%u\t%u\n",
        db->confirm_risky ? 1U : 0U,
        db->recursive_folder_import ? 1U : 0U);
    ok &= fff_write_all(file, line);

    for(size_t i = 0; i < FFF_CUSTOM_CATEGORIES; i++) {
        char name[FFF_MAX_CATEGORY_NAME];
        strlcpy(name, db->custom_names[i], sizeof(name));
        fff_sanitize_field(name);
        snprintf(line, sizeof(line), "CUSTOM\t%u\t%s\n", (unsigned)i, name);
        ok &= fff_write_all(file, line);
    }

    for(size_t i = 0; i < db->watched_folder_count; i++) {
        char folder[FFF_MAX_PATH];
        strlcpy(folder, db->watched_folders[i], sizeof(folder));
        fff_sanitize_field(folder);
        snprintf(line, sizeof(line), "WATCH\t%s\n", folder);
        ok &= fff_write_all(file, line);
    }

    for(size_t i = 0; i < FffCategoryCount; i++) {
        snprintf(
            line,
            sizeof(line),
            "SORT\t%u\t%u\n",
            (unsigned)i,
            (unsigned)db->sort_modes[i]);
        ok &= fff_write_all(file, line);
    }

    for(size_t i = 0; i < db->count; i++) {
        const FffEntry* entry = &db->entries[i];
        char path[FFF_MAX_PATH];
        char name[FFF_MAX_NAME];
        char launcher_id[FFF_MAX_LAUNCHER_ID];
        strlcpy(path, entry->path, sizeof(path));
        strlcpy(name, entry->name, sizeof(name));
        strlcpy(launcher_id, entry->launcher_id, sizeof(launcher_id));
        fff_sanitize_field(path);
        fff_sanitize_field(name);
        fff_sanitize_field(launcher_id);
        snprintf(
            line,
            sizeof(line),
            "ENTRY\t%u\t%u\t%lu\t%lu\t%lu\t%s\t%s\t%s\n",
            entry->favorite ? 1U : 0U,
            (unsigned)entry->category,
            (unsigned long)entry->added_at,
            (unsigned long)entry->last_opened_at,
            (unsigned long)entry->manual_order,
            name,
            launcher_id,
            path);
        ok &= fff_write_all(file, line);
    }

    ok &= storage_file_sync(file);
    storage_file_close(file);
    storage_file_free(file);
    return ok;
}

static char* fff_next_field(char** cursor) {
    if(!cursor || !*cursor) return NULL;
    char* start = *cursor;
    char* tab = strchr(start, '\t');
    if(tab) {
        *tab = '\0';
        *cursor = tab + 1;
    } else {
        *cursor = NULL;
    }
    return start;
}

static bool fff_read_line(File* file, char* line, size_t capacity) {
    if(!file || !line || capacity < 2) return false;
    size_t length = 0;
    bool read_any = false;
    char character = '\0';
    while(storage_file_read(file, &character, 1) == 1) {
        read_any = true;
        if(character == '\n') break;
        if(character == '\r') continue;
        if(length + 1 < capacity) line[length++] = character;
    }
    line[length] = '\0';
    return read_any;
}

bool fff_database_load(Storage* storage, FffDatabase* db) {
    furi_check(storage);
    furi_check(db);

    fff_database_init(db);
    File* file = storage_file_alloc(storage);
    if(!storage_file_open(file, FFF_CONFIG_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        storage_file_close(file);
        if(storage_common_exists(storage, FFF_QFLIPPER_BACKUP_PATH)) {
            storage_simply_mkdir(storage, FFF_CONFIG_DIR);
            if(storage_common_copy(
                   storage, FFF_QFLIPPER_BACKUP_PATH, FFF_CONFIG_PATH) == FSE_OK) {
                if(!storage_file_open(file, FFF_CONFIG_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
                    storage_file_free(file);
                    return false;
                }
            } else {
                storage_file_free(file);
                return false;
            }
        } else {
            storage_file_free(file);
            return false;
        }
    }

    char line[FFF_MAX_PATH + FFF_MAX_NAME + FFF_MAX_LAUNCHER_ID + 128];
    if(!fff_read_line(file, line, sizeof(line)) || strcmp(line, FFF_CONFIG_MAGIC) != 0) {
        storage_file_close(file);
        storage_file_free(file);
        fff_database_init(db);
        return false;
    }

    while(fff_read_line(file, line, sizeof(line))) {
        char* cursor = line;
        char* type = fff_next_field(&cursor);
        if(!type) continue;

        if(strcmp(type, "SET") == 0) {
            char* risky = fff_next_field(&cursor);
            char* recursive = fff_next_field(&cursor);
            if(risky) db->confirm_risky = strtoul(risky, NULL, 10) != 0;
            if(recursive) db->recursive_folder_import = strtoul(recursive, NULL, 10) != 0;
        } else if(strcmp(type, "CUSTOM") == 0) {
            char* index_text = fff_next_field(&cursor);
            char* name = fff_next_field(&cursor);
            if(index_text && name) {
                unsigned long index = strtoul(index_text, NULL, 10);
                if(index < FFF_CUSTOM_CATEGORIES) {
                    strlcpy(db->custom_names[index], name, FFF_MAX_CATEGORY_NAME);
                }
            }
        } else if(strcmp(type, "WATCH") == 0) {
            char* folder = fff_next_field(&cursor);
            if(folder && folder[0] && db->watched_folder_count < FFF_MAX_WATCHED_FOLDERS) {
                strlcpy(
                    db->watched_folders[db->watched_folder_count++],
                    folder,
                    FFF_MAX_PATH);
            }
        } else if(strcmp(type, "SORT") == 0) {
            char* cat_text = fff_next_field(&cursor);
            char* mode_text = fff_next_field(&cursor);
            if(cat_text && mode_text) {
                unsigned long category = strtoul(cat_text, NULL, 10);
                unsigned long mode = strtoul(mode_text, NULL, 10);
                if(category < FffCategoryCount && mode < FffSortCount) {
                    db->sort_modes[category] = (FffSortMode)mode;
                }
            }
        } else if(strcmp(type, "ENTRY") == 0 && db->count < FFF_MAX_FILES) {
            char* favorite = fff_next_field(&cursor);
            char* category = fff_next_field(&cursor);
            char* added = fff_next_field(&cursor);
            char* opened = fff_next_field(&cursor);
            char* order = fff_next_field(&cursor);
            char* name = fff_next_field(&cursor);
            char* launcher_or_path = fff_next_field(&cursor);
            char* path = fff_next_field(&cursor);
            char* launcher_id = launcher_or_path;
            if(!path) {
                path = launcher_or_path;
                launcher_id = NULL;
            }
            if(favorite && category && added && opened && order && name && path) {
                FffEntry* entry = &db->entries[db->count++];
                memset(entry, 0, sizeof(FffEntry));
                entry->favorite = strtoul(favorite, NULL, 10) != 0;
                unsigned long category_value = strtoul(category, NULL, 10);
                entry->category = category_value < FffCategoryCount ?
                                      (FffCategory)category_value :
                                      fff_detect_category(path);
                entry->added_at = (uint32_t)strtoul(added, NULL, 10);
                entry->last_opened_at = (uint32_t)strtoul(opened, NULL, 10);
                entry->manual_order = (uint32_t)strtoul(order, NULL, 10);
                strlcpy(entry->name, name, sizeof(entry->name));
                if(launcher_id) {
                    strlcpy(entry->launcher_id, launcher_id, sizeof(entry->launcher_id));
                }
                strlcpy(entry->path, path, sizeof(entry->path));
            }
        }
    }

    storage_file_close(file);
    storage_file_free(file);
    fff_database_refresh_missing(storage, db);
    return true;
}

bool fff_database_backup(Storage* storage) {
    furi_check(storage);
    storage_simply_mkdir(storage, FFF_CONFIG_DIR);
    storage_common_remove(storage, FFF_BACKUP_PATH);
    const bool sd_ok =
        storage_common_copy(storage, FFF_CONFIG_PATH, FFF_BACKUP_PATH) == FSE_OK;

    storage_simply_mkdir(storage, FFF_QFLIPPER_BACKUP_DIR);
    storage_common_remove(storage, FFF_QFLIPPER_BACKUP_TEMP_PATH);
    bool internal_ok =
        storage_common_copy(
            storage, FFF_CONFIG_PATH, FFF_QFLIPPER_BACKUP_TEMP_PATH) == FSE_OK;
    if(internal_ok) {
        storage_common_remove(storage, FFF_QFLIPPER_BACKUP_PATH);
        internal_ok =
            storage_common_rename(
                storage,
                FFF_QFLIPPER_BACKUP_TEMP_PATH,
                FFF_QFLIPPER_BACKUP_PATH) == FSE_OK;
    }
    if(!internal_ok) storage_common_remove(storage, FFF_QFLIPPER_BACKUP_TEMP_PATH);
    return sd_ok && internal_ok;
}

bool fff_database_restore(Storage* storage, FffDatabase* db) {
    furi_check(storage);
    furi_check(db);
    const char* backup_path = NULL;
    if(storage_common_exists(storage, FFF_BACKUP_PATH)) {
        backup_path = FFF_BACKUP_PATH;
    } else if(storage_common_exists(storage, FFF_QFLIPPER_BACKUP_PATH)) {
        backup_path = FFF_QFLIPPER_BACKUP_PATH;
    } else {
        return false;
    }
    storage_common_remove(storage, FFF_CONFIG_PATH);
    if(storage_common_copy(storage, backup_path, FFF_CONFIG_PATH) != FSE_OK) return false;
    return fff_database_load(storage, db);
}

void fff_database_refresh_missing(Storage* storage, FffDatabase* db) {
    furi_check(storage);
    furi_check(db);
    for(size_t i = 0; i < db->count; i++) {
        db->entries[i].missing = !storage_common_exists(storage, db->entries[i].path);
    }
}

size_t fff_database_cleanup_missing(FffDatabase* db) {
    furi_check(db);
    size_t removed = 0;
    size_t write_index = 0;
    for(size_t read_index = 0; read_index < db->count; read_index++) {
        if(db->entries[read_index].missing) {
            removed++;
            continue;
        }
        if(write_index != read_index) db->entries[write_index] = db->entries[read_index];
        write_index++;
    }
    db->count = write_index;
    return removed;
}

int32_t fff_database_find_path(const FffDatabase* db, const char* path) {
    furi_check(db);
    if(!path) return -1;
    for(size_t i = 0; i < db->count; i++) {
        if(strcmp(db->entries[i].path, path) == 0) return (int32_t)i;
    }
    return -1;
}

bool fff_database_add_path(Storage* storage, FffDatabase* db, const char* path) {
    furi_check(storage);
    furi_check(db);
    if(!path || !path[0] || db->count >= FFF_MAX_FILES) return false;
    if(fff_database_find_path(db, path) >= 0) return false;

    FffEntry* entry = &db->entries[db->count];
    memset(entry, 0, sizeof(FffEntry));
    strlcpy(entry->path, path, sizeof(entry->path));
    fff_basename(path, entry->name, sizeof(entry->name));
    entry->category = fff_detect_category(path);
    entry->added_at = furi_hal_rtc_get_timestamp();
    entry->manual_order = (uint32_t)db->count;
    entry->missing = !storage_common_exists(storage, path);
    db->count++;
    return true;
}

static size_t fff_add_folder_internal(
    Storage* storage,
    FffDatabase* db,
    const char* folder,
    uint8_t depth,
    uint8_t max_depth) {
    if(depth > max_depth || db->count >= FFF_MAX_FILES) return 0;

    File* directory = storage_file_alloc(storage);
    if(!storage_dir_open(directory, folder)) {
        storage_dir_close(directory);
        storage_file_free(directory);
        return 0;
    }

    size_t added = 0;
    FileInfo info;
    char name[FFF_MAX_NAME];
    char child[FFF_MAX_PATH];
    while(db->count < FFF_MAX_FILES && storage_dir_read(directory, &info, name, sizeof(name))) {
        if(strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        snprintf(child, sizeof(child), "%s/%s", folder, name);
        if(file_info_is_dir(&info)) {
            if(depth < max_depth) {
                added += fff_add_folder_internal(storage, db, child, depth + 1, max_depth);
            }
        } else if(fff_database_add_path(storage, db, child)) {
            added++;
        }
    }

    storage_dir_close(directory);
    storage_file_free(directory);
    return added;
}

size_t fff_database_add_folder(
    Storage* storage,
    FffDatabase* db,
    const char* folder,
    uint8_t max_depth) {
    furi_check(storage);
    furi_check(db);
    if(!folder || !folder[0]) return 0;
    return fff_add_folder_internal(storage, db, folder, 0, max_depth);
}

bool fff_database_watch_folder(FffDatabase* db, const char* folder) {
    furi_check(db);
    if(!folder || !folder[0]) return false;
    for(size_t i = 0; i < db->watched_folder_count; i++) {
        if(strcmp(db->watched_folders[i], folder) == 0) return true;
    }
    if(db->watched_folder_count >= FFF_MAX_WATCHED_FOLDERS) return false;
    strlcpy(
        db->watched_folders[db->watched_folder_count++],
        folder,
        FFF_MAX_PATH);
    return true;
}

size_t fff_database_sync_watched_folders(Storage* storage, FffDatabase* db) {
    furi_check(storage);
    furi_check(db);
    size_t added = 0;
    const uint8_t depth = db->recursive_folder_import ? FFF_FOLDER_SCAN_DEPTH : 0;
    for(size_t i = 0; i < db->watched_folder_count && db->count < FFF_MAX_FILES; i++) {
        added += fff_database_add_folder(storage, db, db->watched_folders[i], depth);
    }
    return added;
}

void fff_database_clear_watched_folders(FffDatabase* db) {
    furi_check(db);
    memset(db->watched_folders, 0, sizeof(db->watched_folders));
    db->watched_folder_count = 0;
}

static bool fff_path_is_in_folder(const char* path, const char* folder) {
    const size_t folder_length = strlen(folder);
    if(folder_length == 0 || strncmp(path, folder, folder_length) != 0) return false;
    return folder[folder_length - 1] == '/' || path[folder_length] == '/';
}

size_t fff_database_folder_entry_count(const FffDatabase* db, size_t folder_index) {
    furi_check(db);
    if(folder_index >= db->watched_folder_count) return 0;
    size_t count = 0;
    const char* folder = db->watched_folders[folder_index];
    for(size_t i = 0; i < db->count; i++) {
        if(fff_path_is_in_folder(db->entries[i].path, folder)) count++;
    }
    return count;
}

size_t fff_database_remove_watched_folder(FffDatabase* db, size_t folder_index) {
    furi_check(db);
    if(folder_index >= db->watched_folder_count) return 0;

    char folder[FFF_MAX_PATH];
    strlcpy(folder, db->watched_folders[folder_index], sizeof(folder));

    size_t removed = 0;
    size_t write_index = 0;
    for(size_t read_index = 0; read_index < db->count; read_index++) {
        if(fff_path_is_in_folder(db->entries[read_index].path, folder)) {
            removed++;
            continue;
        }
        if(write_index != read_index) db->entries[write_index] = db->entries[read_index];
        write_index++;
    }
    db->count = write_index;

    for(size_t i = folder_index; i + 1 < db->watched_folder_count; i++) {
        strlcpy(
            db->watched_folders[i],
            db->watched_folders[i + 1],
            sizeof(db->watched_folders[i]));
    }
    db->watched_folder_count--;
    db->watched_folders[db->watched_folder_count][0] = '\0';
    return removed;
}

void fff_database_remove(FffDatabase* db, size_t index) {
    furi_check(db);
    if(index >= db->count) return;
    for(size_t i = index; i + 1 < db->count; i++) {
        db->entries[i] = db->entries[i + 1];
    }
    db->count--;
}
