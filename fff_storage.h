#pragma once

#include "fff_types.h"

void fff_database_init(FffDatabase* db);
bool fff_database_load(Storage* storage, FffDatabase* db);
bool fff_database_save(Storage* storage, const FffDatabase* db);
bool fff_database_backup(Storage* storage);
bool fff_database_restore(Storage* storage, FffDatabase* db);
void fff_database_refresh_missing(Storage* storage, FffDatabase* db);
size_t fff_database_cleanup_missing(FffDatabase* db);
int32_t fff_database_find_path(const FffDatabase* db, const char* path);
bool fff_database_add_path(Storage* storage, FffDatabase* db, const char* path);
size_t fff_database_add_folder(
    Storage* storage,
    FffDatabase* db,
    const char* folder,
    uint8_t max_depth);
bool fff_database_watch_folder(FffDatabase* db, const char* folder);
size_t fff_database_sync_watched_folders(Storage* storage, FffDatabase* db);
void fff_database_clear_watched_folders(FffDatabase* db);
size_t fff_database_folder_entry_count(const FffDatabase* db, size_t folder_index);
size_t fff_database_remove_watched_folder(FffDatabase* db, size_t folder_index);
void fff_database_remove(FffDatabase* db, size_t index);
