#include "fff_launch.h"
#include "fff_storage.h"
#include "fff_types.h"

#include <dialogs/dialogs.h>
#include <datetime/datetime.h>
#include <furi_hal_rtc.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/text_input.h>
#include <input/input.h>
#include <storage/storage.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "FileFavorites"
#define HOME_ACTIONS 4
#define HOME_ITEM_COUNT (FffCategoryCount + HOME_ACTIONS)
#define ACTION_ITEM_COUNT 11
#define SETTINGS_ITEM_COUNT 13

typedef enum {
    FffScreenHome = 0,
    FffScreenFiles,
    FffScreenActions,
    FffScreenSort,
    FffScreenMoveCategory,
    FffScreenSettings,
    FffScreenWatchedFolders,
    FffScreenInfo,
} FffScreen;

typedef enum {
    FffHomeAddFile = FffCategoryCount,
    FffHomeAddFolder,
    FffHomeSearch,
    FffHomeSettings,
} FffHomeAction;

typedef enum {
    FffActionOpen = 0,
    FffActionFavorite,
    FffActionInfo,
    FffActionRename,
    FffActionSetLauncher,
    FffActionSort,
    FffActionMoveUp,
    FffActionMoveDown,
    FffActionMoveCategory,
    FffActionRelink,
    FffActionRemove,
} FffAction;

typedef enum {
    FffSettingConfirmRisky = 0,
    FffSettingRecursiveImport,
    FffSettingSyncWatched,
    FffSettingManageWatched,
    FffSettingRenameCustom1,
    FffSettingRenameCustom2,
    FffSettingRenameCustom3,
    FffSettingRenameCustom4,
    FffSettingBackup,
    FffSettingRestore,
    FffSettingRescan,
    FffSettingCleanMissing,
    FffSettingAbout,
} FffSetting;

typedef struct {
    ViewDispatcher* dispatcher;
    bool accepted;
} FffTextInputContext;

typedef struct {
    Gui* gui;
    DialogsApp* dialogs;
    Storage* storage;
    ViewPort* viewport;
    FuriMessageQueue* queue;

    FffDatabase db;
    FffScreen screen;
    FffScreen return_screen;
    bool running;
    bool launch_queued;

    uint16_t selection;
    uint16_t scroll;
    uint16_t saved_home_selection;
    uint16_t saved_file_selection;
    uint16_t saved_file_scroll;

    FffCategory current_category;
    bool search_active;
    char search_query[FFF_MAX_NAME];

    size_t visible_indices[FFF_MAX_FILES];
    size_t visible_count;
    size_t active_entry_index;

    uint16_t info_scroll;
    uint64_t info_size;
    uint32_t info_modified;
} FffApp;

static void fff_refresh_visible(FffApp* app);
static void fff_save(FffApp* app);

static uint32_t fff_get_timestamp(Storage* storage, const char* path) {
    uint32_t timestamp = 0;
    if(storage_common_timestamp(storage, path, &timestamp) != FSE_OK) return 0;
    return timestamp;
}

static void fff_text_input_done(void* context) {
    FffTextInputContext* input = context;
    input->accepted = true;
    view_dispatcher_stop(input->dispatcher);
}

static bool fff_run_text_input(
    FffApp* app,
    const char* header,
    char* buffer,
    size_t buffer_size,
    bool clear_default) {
    gui_remove_view_port(app->gui, app->viewport);

    ViewDispatcher* dispatcher = view_dispatcher_alloc();
    TextInput* text_input = text_input_alloc();
    FffTextInputContext context = {
        .dispatcher = dispatcher,
        .accepted = false,
    };

    view_dispatcher_attach_to_gui(dispatcher, app->gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_add_view(dispatcher, 0, text_input_get_view(text_input));
    text_input_set_header_text(text_input, header);
    text_input_set_result_callback(
        text_input,
        fff_text_input_done,
        &context,
        buffer,
        buffer_size,
        clear_default);
    view_dispatcher_switch_to_view(dispatcher, 0);
    view_dispatcher_run(dispatcher);

    view_dispatcher_remove_view(dispatcher, 0);
    text_input_free(text_input);
    view_dispatcher_free(dispatcher);

    gui_add_view_port(app->gui, app->viewport, GuiLayerFullscreen);
    view_port_update(app->viewport);
    return context.accepted;
}

static DialogMessageButton fff_dialog(
    FffApp* app,
    const char* header,
    const char* text,
    const char* left,
    const char* center,
    const char* right) {
    DialogMessage* message = dialog_message_alloc();
    dialog_message_set_header(message, header, 64, 3, AlignCenter, AlignTop);
    dialog_message_set_text(message, text, 64, 30, AlignCenter, AlignCenter);
    dialog_message_set_buttons(message, left, center, right);
    DialogMessageButton result = dialog_message_show(app->dialogs, message);
    dialog_message_free(message);
    return result;
}

static void fff_notice(FffApp* app, const char* header, const char* text) {
    fff_dialog(app, header, text, NULL, "OK", NULL);
}

static bool fff_confirm(FffApp* app, const char* header, const char* text) {
    return fff_dialog(app, header, text, "Cancel", NULL, "OK") == DialogMessageButtonRight;
}

static bool fff_contains_ci(const char* text, const char* query) {
    if(!query || !query[0]) return true;
    if(!text) return false;
    const size_t query_len = strlen(query);
    for(const char* cursor = text; *cursor; cursor++) {
        size_t i = 0;
        while(i < query_len && cursor[i]) {
            char a = cursor[i];
            char b = query[i];
            if(a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if(b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if(a != b) break;
            i++;
        }
        if(i == query_len) return true;
    }
    return false;
}

static bool fff_entry_matches_view(const FffApp* app, const FffEntry* entry) {
    if(app->search_active &&
       !fff_contains_ci(entry->name, app->search_query) &&
       !fff_contains_ci(entry->path, app->search_query)) {
        return false;
    }

    switch(app->current_category) {
    case FffCategoryAll:
        return true;
    case FffCategoryFavorites:
        return entry->favorite;
    case FffCategoryRecent:
        return entry->last_opened_at != 0;
    default:
        return entry->category == app->current_category;
    }
}

static int fff_compare_entries(
    const FffApp* app,
    const FffEntry* left,
    const FffEntry* right,
    FffSortMode mode) {
    int result = 0;
    switch(mode) {
    case FffSortNameAsc:
        result = fff_ascii_casecmp(left->name, right->name);
        break;
    case FffSortNameDesc:
        result = -fff_ascii_casecmp(left->name, right->name);
        break;
    case FffSortAddedNewest:
        result = left->added_at == right->added_at ? 0 : (left->added_at > right->added_at ? -1 : 1);
        break;
    case FffSortLastOpened:
        result = left->last_opened_at == right->last_opened_at ?
                     0 :
                     (left->last_opened_at > right->last_opened_at ? -1 : 1);
        break;
    case FffSortType: {
        const char* left_ext = fff_extension(left->path);
        const char* right_ext = fff_extension(right->path);
        result = fff_ascii_casecmp(left_ext, right_ext);
        if(result == 0) result = fff_ascii_casecmp(left->name, right->name);
        break;
    }
    case FffSortManual:
    default:
        result = left->manual_order == right->manual_order ?
                     0 :
                     (left->manual_order < right->manual_order ? -1 : 1);
        break;
    }
    UNUSED(app);
    return result;
}

static void fff_refresh_visible(FffApp* app) {
    app->visible_count = 0;
    for(size_t i = 0; i < app->db.count; i++) {
        if(fff_entry_matches_view(app, &app->db.entries[i])) {
            app->visible_indices[app->visible_count++] = i;
        }
    }

    FffSortMode mode = app->db.sort_modes[app->current_category];
    if(app->current_category == FffCategoryRecent) mode = FffSortLastOpened;

    for(size_t i = 1; i < app->visible_count; i++) {
        size_t key = app->visible_indices[i];
        size_t j = i;
        while(j > 0 &&
              fff_compare_entries(
                  app,
                  &app->db.entries[app->visible_indices[j - 1]],
                  &app->db.entries[key],
                  mode) > 0) {
            app->visible_indices[j] = app->visible_indices[j - 1];
            j--;
        }
        app->visible_indices[j] = key;
    }

    if(app->current_category == FffCategoryRecent && app->visible_count > FFF_RECENT_LIMIT) {
        app->visible_count = FFF_RECENT_LIMIT;
    }
    if(app->visible_count == 0) {
        app->selection = 0;
        app->scroll = 0;
    } else if(app->selection >= app->visible_count) {
        app->selection = (uint16_t)(app->visible_count - 1);
    }
}

static void fff_adjust_scroll(FffApp* app, size_t item_count) {
    if(item_count == 0) {
        app->selection = 0;
        app->scroll = 0;
        return;
    }
    if(app->selection >= item_count) app->selection = (uint16_t)(item_count - 1);
    if(app->selection < app->scroll) app->scroll = app->selection;
    if(app->selection >= app->scroll + FFF_MAX_VISIBLE_ROWS) {
        app->scroll = (uint16_t)(app->selection - FFF_MAX_VISIBLE_ROWS + 1);
    }
}

static size_t fff_category_count(const FffApp* app, FffCategory category) {
    if(category == FffCategoryAll) return app->db.count;
    size_t count = 0;
    for(size_t i = 0; i < app->db.count; i++) {
        const FffEntry* entry = &app->db.entries[i];
        if((category == FffCategoryFavorites && entry->favorite) ||
           (category == FffCategoryRecent && entry->last_opened_at) ||
           (category > FffCategoryRecent && entry->category == category)) {
            count++;
        }
    }
    if(category == FffCategoryRecent && count > FFF_RECENT_LIMIT) count = FFF_RECENT_LIMIT;
    return count;
}

static void fff_draw_header(Canvas* canvas, const char* title) {
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 10, title);
    canvas_draw_line(canvas, 0, 13, 127, 13);
}

static void fff_draw_row(
    Canvas* canvas,
    uint8_t row,
    const char* text,
    const char* suffix,
    bool selected,
    bool missing) {
    const uint8_t y = (uint8_t)(16 + row * 10);
    if(selected) {
        canvas_draw_box(canvas, 0, y - 1, 128, 10);
        canvas_set_color(canvas, ColorWhite);
    }
    canvas_set_font(canvas, FontSecondary);
    char display[31];
    if(missing) {
        snprintf(display, sizeof(display), "! %s", text);
    } else {
        strlcpy(display, text, sizeof(display));
    }
    canvas_draw_str(canvas, 3, y + 7, display);
    if(suffix && suffix[0]) {
        uint8_t width = canvas_string_width(canvas, suffix);
        canvas_draw_str(canvas, (uint8_t)(125 - width), y + 7, suffix);
    }
    if(selected) canvas_set_color(canvas, ColorBlack);
}

static void fff_draw_scrollbar(Canvas* canvas, size_t count, uint16_t scroll) {
    if(count <= FFF_MAX_VISIBLE_ROWS) return;
    canvas_draw_frame(canvas, 126, 15, 2, 49);
    uint8_t thumb = (uint8_t)((49 * FFF_MAX_VISIBLE_ROWS) / count);
    if(thumb < 5) thumb = 5;
    uint8_t max_offset = (uint8_t)(49 - thumb);
    uint8_t offset = count > FFF_MAX_VISIBLE_ROWS ?
                         (uint8_t)((max_offset * scroll) / (count - FFF_MAX_VISIBLE_ROWS)) :
                         0;
    canvas_draw_box(canvas, 126, (uint8_t)(15 + offset), 2, thumb);
}

static void fff_draw_home(Canvas* canvas, FffApp* app) {
    fff_draw_header(canvas, FFF_APP_NAME);
    fff_adjust_scroll(app, HOME_ITEM_COUNT);

    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        size_t item = app->scroll + row;
        if(item >= HOME_ITEM_COUNT) break;
        char suffix[8] = "";
        const char* label = NULL;
        if(item < FffCategoryCount) {
            label = fff_category_name(&app->db, (FffCategory)item);
            snprintf(suffix, sizeof(suffix), "%u", (unsigned)fff_category_count(app, (FffCategory)item));
        } else {
            switch(item) {
            case FffHomeAddFile:
                label = "+ Add file";
                break;
            case FffHomeAddFolder:
                label = "+ Add folder";
                break;
            case FffHomeSearch:
                label = "Search";
                break;
            default:
                label = "Settings";
                break;
            }
        }
        fff_draw_row(canvas, row, label, suffix, item == app->selection, false);
    }
    fff_draw_scrollbar(canvas, HOME_ITEM_COUNT, app->scroll);
}

static void fff_draw_files(Canvas* canvas, FffApp* app) {
    char title[32];
    if(app->search_active) {
        snprintf(title, sizeof(title), "Search: %.20s", app->search_query);
    } else {
        strlcpy(title, fff_category_name(&app->db, app->current_category), sizeof(title));
    }
    fff_draw_header(canvas, title);
    fff_refresh_visible(app);
    fff_adjust_scroll(app, app->visible_count);

    if(app->visible_count == 0) {
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(canvas, 64, 36, AlignCenter, AlignCenter, "No files added");
        canvas_draw_str_aligned(canvas, 64, 50, AlignCenter, AlignCenter, "Back: categories");
        return;
    }

    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        size_t visible = app->scroll + row;
        if(visible >= app->visible_count) break;
        const FffEntry* entry = &app->db.entries[app->visible_indices[visible]];
        char suffix[5] = "";
        if(entry->favorite) strlcpy(suffix, "*", sizeof(suffix));
        fff_draw_row(
            canvas,
            row,
            entry->name,
            suffix,
            visible == app->selection,
            entry->missing);
    }
    fff_draw_scrollbar(canvas, app->visible_count, app->scroll);
}

static const char* fff_action_name(FffAction action, const FffEntry* entry) {
    switch(action) {
    case FffActionOpen:
        return "Open in original app";
    case FffActionFavorite:
        return entry && entry->favorite ? "Remove favorite" : "Add to favorites";
    case FffActionInfo:
        return "File information";
    case FffActionRename:
        return "Rename shortcut";
    case FffActionSetLauncher:
        return "Set launcher app ID";
    case FffActionSort:
        return "Sort this list";
    case FffActionMoveUp:
        return "Move up";
    case FffActionMoveDown:
        return "Move down";
    case FffActionMoveCategory:
        return "Move to category";
    case FffActionRelink:
        return "Relink file";
    case FffActionRemove:
        return "Remove from app";
    default:
        return "";
    }
}

static void fff_draw_actions(Canvas* canvas, FffApp* app) {
    const FffEntry* entry = app->active_entry_index < app->db.count ?
                                &app->db.entries[app->active_entry_index] :
                                NULL;
    fff_draw_header(canvas, entry ? entry->name : "File actions");
    fff_adjust_scroll(app, ACTION_ITEM_COUNT);
    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        size_t item = app->scroll + row;
        if(item >= ACTION_ITEM_COUNT) break;
        fff_draw_row(
            canvas,
            row,
            fff_action_name((FffAction)item, entry),
            NULL,
            item == app->selection,
            false);
    }
    fff_draw_scrollbar(canvas, ACTION_ITEM_COUNT, app->scroll);
}

static void fff_draw_sort(Canvas* canvas, FffApp* app) {
    fff_draw_header(canvas, "Sort list");
    fff_adjust_scroll(app, FffSortCount);
    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        size_t item = app->scroll + row;
        if(item >= FffSortCount) break;
        const char* marker = app->db.sort_modes[app->current_category] == (FffSortMode)item ? "x" : "";
        fff_draw_row(
            canvas,
            row,
            fff_sort_mode_name((FffSortMode)item),
            marker,
            item == app->selection,
            false);
    }
}

static void fff_draw_move_category(Canvas* canvas, FffApp* app) {
    const size_t first = FffCategorySubGhz;
    const size_t count = FffCategoryCount - first;
    fff_draw_header(canvas, "Move to category");
    fff_adjust_scroll(app, count);
    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        size_t item = app->scroll + row;
        if(item >= count) break;
        FffCategory category = (FffCategory)(first + item);
        fff_draw_row(
            canvas,
            row,
            fff_category_name(&app->db, category),
            NULL,
            item == app->selection,
            false);
    }
    fff_draw_scrollbar(canvas, count, app->scroll);
}

static const char* fff_setting_name(FffSetting setting) {
    switch(setting) {
    case FffSettingConfirmRisky:
        return "Confirm risky files";
    case FffSettingRecursiveImport:
        return "Recursive folders";
    case FffSettingSyncWatched:
        return "Sync watched folders";
    case FffSettingManageWatched:
        return "Imported folders";
    case FffSettingRenameCustom1:
        return "Rename Custom 1";
    case FffSettingRenameCustom2:
        return "Rename Custom 2";
    case FffSettingRenameCustom3:
        return "Rename Custom 3";
    case FffSettingRenameCustom4:
        return "Rename Custom 4";
    case FffSettingBackup:
        return "Create backup";
    case FffSettingRestore:
        return "Restore backup";
    case FffSettingRescan:
        return "Rescan missing files";
    case FffSettingCleanMissing:
        return "Remove missing files";
    case FffSettingAbout:
        return "About / controls";
    default:
        return "";
    }
}

static void fff_draw_settings(Canvas* canvas, FffApp* app) {
    fff_draw_header(canvas, "Settings");
    fff_adjust_scroll(app, SETTINGS_ITEM_COUNT);
    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        size_t item = app->scroll + row;
        if(item >= SETTINGS_ITEM_COUNT) break;
        char suffix[5] = "";
        if(item == FffSettingConfirmRisky) strlcpy(suffix, app->db.confirm_risky ? "On" : "Off", sizeof(suffix));
        if(item == FffSettingRecursiveImport) {
            strlcpy(suffix, app->db.recursive_folder_import ? "On" : "Off", sizeof(suffix));
        }
        if(item == FffSettingManageWatched) {
            snprintf(suffix, sizeof(suffix), "%u", (unsigned)app->db.watched_folder_count);
        }
        fff_draw_row(
            canvas,
            row,
            fff_setting_name((FffSetting)item),
            suffix,
            item == app->selection,
            false);
    }
    fff_draw_scrollbar(canvas, SETTINGS_ITEM_COUNT, app->scroll);
}

static void fff_draw_watched_folders(Canvas* canvas, FffApp* app) {
    fff_draw_header(canvas, "Imported folders");
    const size_t count = app->db.watched_folder_count;
    fff_adjust_scroll(app, count);
    if(count == 0) {
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str(canvas, 3, 28, "No imported folders");
        return;
    }
    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        const size_t item = app->scroll + row;
        if(item >= count) break;
        char suffix[8];
        const char* display_path = app->db.watched_folders[item];
        if(strncmp(display_path, EXT_PATH(""), strlen(EXT_PATH(""))) == 0) {
            display_path += strlen(EXT_PATH(""));
            if(display_path[0] == '/') display_path++;
        }
        snprintf(
            suffix,
            sizeof(suffix),
            "%u",
            (unsigned)fff_database_folder_entry_count(&app->db, item));
        fff_draw_row(canvas, row, display_path, suffix, item == app->selection, false);
    }
    fff_draw_scrollbar(canvas, count, app->scroll);
}

static void fff_format_size(uint64_t size, char* out, size_t out_size) {
    if(size >= 1024 * 1024) {
        snprintf(out, out_size, "%lu.%lu MB", (unsigned long)(size / (1024 * 1024)), (unsigned long)((size / 1024) % 1024) / 103);
    } else if(size >= 1024) {
        snprintf(out, out_size, "%lu.%lu KB", (unsigned long)(size / 1024), (unsigned long)((size % 1024) / 103));
    } else {
        snprintf(out, out_size, "%lu B", (unsigned long)size);
    }
}

static void fff_draw_info(Canvas* canvas, FffApp* app) {
    fff_draw_header(canvas, "File information");
    if(app->active_entry_index >= app->db.count) return;
    const FffEntry* entry = &app->db.entries[app->active_entry_index];
    char size_text[24];
    char modified[32];
    char category[32];
    char launcher[32];
    fff_format_size(app->info_size, size_text, sizeof(size_text));
    if(app->info_modified) {
        DateTime datetime;
        datetime_timestamp_to_datetime(app->info_modified, &datetime);
        snprintf(
            modified,
            sizeof(modified),
            "Modified: %02u.%02u.%04u %02u:%02u",
            datetime.day,
            datetime.month,
            datetime.year,
            datetime.hour,
            datetime.minute);
    } else {
        strlcpy(modified, "Modified: unknown", sizeof(modified));
    }
    snprintf(category, sizeof(category), "Type: %s", fff_category_name(&app->db, entry->category));
    const char* launch_id = fff_launcher_for_entry(entry);
    snprintf(launcher, sizeof(launcher), "App: %s", launch_id ? launch_id : "not assigned");

    const char* lines[] = {
        entry->name,
        category,
        size_text,
        modified,
        launcher,
        entry->missing ? "Status: MISSING" : "Status: available",
        "Path:",
        entry->path,
    };
    const size_t line_count = COUNT_OF(lines);
    if((size_t)app->info_scroll + FFF_MAX_VISIBLE_ROWS > line_count && line_count > FFF_MAX_VISIBLE_ROWS) {
        app->info_scroll = (uint16_t)(line_count - FFF_MAX_VISIBLE_ROWS);
    }
    for(uint8_t row = 0; row < FFF_MAX_VISIBLE_ROWS; row++) {
        size_t line = app->info_scroll + row;
        if(line >= line_count) break;
        char clipped[32];
        strlcpy(clipped, lines[line], sizeof(clipped));
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str(canvas, 2, (uint8_t)(23 + row * 10), clipped);
    }
    fff_draw_scrollbar(canvas, line_count, app->info_scroll);
}

static void fff_draw_callback(Canvas* canvas, void* context) {
    FffApp* app = context;
    canvas_clear(canvas);
    canvas_set_color(canvas, ColorBlack);
    switch(app->screen) {
    case FffScreenHome:
        fff_draw_home(canvas, app);
        break;
    case FffScreenFiles:
        fff_draw_files(canvas, app);
        break;
    case FffScreenActions:
        fff_draw_actions(canvas, app);
        break;
    case FffScreenSort:
        fff_draw_sort(canvas, app);
        break;
    case FffScreenMoveCategory:
        fff_draw_move_category(canvas, app);
        break;
    case FffScreenSettings:
        fff_draw_settings(canvas, app);
        break;
    case FffScreenWatchedFolders:
        fff_draw_watched_folders(canvas, app);
        break;
    case FffScreenInfo:
        fff_draw_info(canvas, app);
        break;
    }
}

static void fff_input_callback(InputEvent* event, void* context) {
    FffApp* app = context;
    furi_message_queue_put(app->queue, event, 0);
}

static void fff_save(FffApp* app) {
    if(!fff_database_save(app->storage, &app->db)) {
        FURI_LOG_E(TAG, "Could not save database");
    }
}

static void fff_open_category(FffApp* app, FffCategory category) {
    app->saved_home_selection = app->selection;
    app->current_category = category;
    app->search_active = false;
    app->search_query[0] = '\0';
    app->selection = 0;
    app->scroll = 0;
    app->screen = FffScreenFiles;
    fff_refresh_visible(app);
}

static bool fff_browse_path(FffApp* app, bool folder, char* out, size_t out_size) {
    FuriString* result = furi_string_alloc();
    FuriString* start = furi_string_alloc_set(EXT_PATH(""));
    DialogsFileBrowserOptions options;
    dialog_file_browser_set_basic_options(&options, "*", NULL);
    options.base_path = EXT_PATH("");
    options.hide_ext = false;
    options.skip_assets = false;

    bool selected = dialog_file_browser_show(app->dialogs, result, start, &options);
    if(selected) {
        strlcpy(out, furi_string_get_cstr(result), out_size);
        if(folder) {
            char* separator = strrchr(out, '/');
            if(separator && separator != out) {
                *separator = '\0';
            } else {
                selected = false;
            }
        }
    }
    furi_string_free(start);
    furi_string_free(result);
    return selected;
}

static void fff_add_file(FffApp* app) {
    char path[FFF_MAX_PATH];
    if(!fff_browse_path(app, false, path, sizeof(path))) return;
    if(fff_database_add_path(app->storage, &app->db, path)) {
        fff_save(app);
        fff_notice(app, "File added", "Added to All Files\nand detected category");
    } else {
        fff_notice(app, "Not added", "Already in the list\nor list is full");
    }
}

static void fff_add_folder(FffApp* app) {
    fff_notice(app, "Select folder", "Select any file inside\nthe desired folder");
    char path[FFF_MAX_PATH];
    if(!fff_browse_path(app, true, path, sizeof(path))) return;
    uint8_t depth = app->db.recursive_folder_import ? FFF_FOLDER_SCAN_DEPTH : 0;
    const bool watched = fff_database_watch_folder(&app->db, path);
    size_t added = fff_database_add_folder(app->storage, &app->db, path, depth);
    fff_save(app);
    char message[64];
    snprintf(
        message,
        sizeof(message),
        "%u files added\nAuto-sync: %s",
        (unsigned)added,
        watched ? "enabled" : "watch list full");
    fff_notice(app, "Folder imported", message);
}

static void fff_start_search(FffApp* app) {
    char query[FFF_MAX_NAME] = "";
    if(!fff_run_text_input(app, "Search files", query, sizeof(query), true)) return;
    if(!query[0]) return;
    strlcpy(app->search_query, query, sizeof(app->search_query));
    app->search_active = true;
    app->current_category = FffCategoryAll;
    app->selection = 0;
    app->scroll = 0;
    app->screen = FffScreenFiles;
    fff_refresh_visible(app);
}

static bool fff_prepare_info(FffApp* app) {
    if(app->active_entry_index >= app->db.count) return false;
    FffEntry* entry = &app->db.entries[app->active_entry_index];
    app->info_size = 0;
    app->info_modified = fff_get_timestamp(app->storage, entry->path);
    File* file = storage_file_alloc(app->storage);
    if(storage_file_open(file, entry->path, FSAM_READ, FSOM_OPEN_EXISTING)) {
        app->info_size = storage_file_size(file);
    }
    storage_file_close(file);
    storage_file_free(file);
    app->info_scroll = 0;
    return true;
}

static void fff_try_launch(FffApp* app) {
    if(app->active_entry_index >= app->db.count) return;
    FffEntry* entry = &app->db.entries[app->active_entry_index];
    if(entry->missing) {
        fff_notice(app, "File missing", "Use Relink file\nin the long-press menu");
        return;
    }
    if(!fff_launcher_for_entry(entry)) {
        fff_notice(app, "No launcher", "This file type has no\nassigned original app");
        return;
    }
    const FffCategory detected_category = fff_detect_category(entry->path);
    const bool risky = fff_category_is_risky(entry->category) ||
                       fff_category_is_risky(detected_category);
    if(app->db.confirm_risky && risky) {
        if(!fff_confirm(app, "Open file?", "This type can transmit\nor execute actions")) return;
    }

    entry->last_opened_at = furi_hal_rtc_get_timestamp();
    fff_save(app);
    if(fff_launch_entry_deferred(entry)) {
        app->launch_queued = true;
        app->running = false;
    } else {
        fff_notice(app, "Could not open", "Original app was not\nfound by the loader");
    }
}

static void fff_open_selected_file(FffApp* app, bool actions) {
    fff_refresh_visible(app);
    if(app->selection >= app->visible_count) return;
    app->active_entry_index = app->visible_indices[app->selection];
    if(actions) {
        app->saved_file_selection = app->selection;
        app->saved_file_scroll = app->scroll;
        app->selection = 0;
        app->scroll = 0;
        app->screen = FffScreenActions;
    } else {
        fff_try_launch(app);
    }
}

static void fff_manual_move(FffApp* app, bool down) {
    fff_refresh_visible(app);
    if(app->visible_count < 2 || app->saved_file_selection >= app->visible_count) return;
    size_t position = app->saved_file_selection;
    if((!down && position == 0) || (down && position + 1 >= app->visible_count)) return;
    size_t other_position = down ? position + 1 : position - 1;
    FffEntry* entry = &app->db.entries[app->visible_indices[position]];
    FffEntry* other = &app->db.entries[app->visible_indices[other_position]];
    uint32_t order = entry->manual_order;
    entry->manual_order = other->manual_order;
    other->manual_order = order;
    app->db.sort_modes[app->current_category] = FffSortManual;
    app->saved_file_selection = (uint16_t)other_position;
    fff_save(app);
}

static void fff_rename_shortcut(FffApp* app) {
    if(app->active_entry_index >= app->db.count) return;
    FffEntry* entry = &app->db.entries[app->active_entry_index];
    char name[FFF_MAX_NAME];
    strlcpy(name, entry->name, sizeof(name));
    if(fff_run_text_input(app, "Shortcut name", name, sizeof(name), false) && name[0]) {
        strlcpy(entry->name, name, sizeof(entry->name));
        fff_save(app);
    }
}

static void fff_set_launcher(FffApp* app) {
    if(app->active_entry_index >= app->db.count) return;
    FffEntry* entry = &app->db.entries[app->active_entry_index];
    char launcher_id[FFF_MAX_LAUNCHER_ID];
    strlcpy(
        launcher_id,
        entry->launcher_id[0] ? entry->launcher_id : "auto",
        sizeof(launcher_id));
    if(fff_run_text_input(
           app,
           "App ID (auto resets)",
           launcher_id,
           sizeof(launcher_id),
           false)) {
        if(!launcher_id[0] || fff_ascii_casecmp(launcher_id, "auto") == 0) {
            entry->launcher_id[0] = '\0';
        } else {
            strlcpy(entry->launcher_id, launcher_id, sizeof(entry->launcher_id));
        }
        fff_save(app);
    }
}

static void fff_relink(FffApp* app) {
    if(app->active_entry_index >= app->db.count) return;
    char path[FFF_MAX_PATH];
    if(!fff_browse_path(app, false, path, sizeof(path))) return;
    int32_t duplicate = fff_database_find_path(&app->db, path);
    if(duplicate >= 0 && (size_t)duplicate != app->active_entry_index) {
        fff_notice(app, "Already linked", "That file already exists\nin this favorites list");
        return;
    }
    FffEntry* entry = &app->db.entries[app->active_entry_index];
    strlcpy(entry->path, path, sizeof(entry->path));
    fff_basename(path, entry->name, sizeof(entry->name));
    entry->missing = false;
    if(entry->category < FffCategoryCustom1) entry->category = fff_detect_category(path);
    fff_save(app);
}

static void fff_handle_home_ok(FffApp* app) {
    if(app->selection < FffCategoryCount) {
        fff_open_category(app, (FffCategory)app->selection);
        return;
    }
    switch(app->selection) {
    case FffHomeAddFile:
        fff_add_file(app);
        break;
    case FffHomeAddFolder:
        fff_add_folder(app);
        break;
    case FffHomeSearch:
        fff_start_search(app);
        break;
    case FffHomeSettings:
        app->saved_home_selection = app->selection;
        app->selection = 0;
        app->scroll = 0;
        app->screen = FffScreenSettings;
        break;
    default:
        break;
    }
}

static void fff_handle_action_ok(FffApp* app) {
    if(app->active_entry_index >= app->db.count) return;
    FffEntry* entry = &app->db.entries[app->active_entry_index];
    switch((FffAction)app->selection) {
    case FffActionOpen:
        fff_try_launch(app);
        break;
    case FffActionFavorite:
        entry->favorite = !entry->favorite;
        fff_save(app);
        break;
    case FffActionInfo:
        if(fff_prepare_info(app)) {
            app->screen = FffScreenInfo;
            app->selection = 0;
            app->scroll = 0;
        }
        break;
    case FffActionRename:
        fff_rename_shortcut(app);
        break;
    case FffActionSetLauncher:
        fff_set_launcher(app);
        break;
    case FffActionSort:
        app->selection = app->db.sort_modes[app->current_category];
        app->scroll = 0;
        app->screen = FffScreenSort;
        break;
    case FffActionMoveUp:
        fff_manual_move(app, false);
        break;
    case FffActionMoveDown:
        fff_manual_move(app, true);
        break;
    case FffActionMoveCategory:
        app->selection = 0;
        app->scroll = 0;
        app->screen = FffScreenMoveCategory;
        break;
    case FffActionRelink:
        fff_relink(app);
        break;
    case FffActionRemove:
        if(fff_confirm(app, "Remove entry?", "The original file\nwill not be deleted")) {
            fff_database_remove(&app->db, app->active_entry_index);
            fff_save(app);
            app->selection = app->saved_file_selection;
            app->scroll = app->saved_file_scroll;
            app->screen = FffScreenFiles;
            fff_refresh_visible(app);
        }
        break;
    }
}

static void fff_handle_setting_ok(FffApp* app) {
    const FffSetting setting = (FffSetting)app->selection;
    if(setting == FffSettingConfirmRisky) {
        app->db.confirm_risky = !app->db.confirm_risky;
        fff_save(app);
    } else if(setting == FffSettingRecursiveImport) {
        app->db.recursive_folder_import = !app->db.recursive_folder_import;
        fff_save(app);
    } else if(setting == FffSettingSyncWatched) {
        size_t added = fff_database_sync_watched_folders(app->storage, &app->db);
        fff_save(app);
        char message[48];
        snprintf(message, sizeof(message), "%u new files found", (unsigned)added);
        fff_notice(app, "Watched folders", message);
    } else if(setting == FffSettingManageWatched) {
        if(app->db.watched_folder_count == 0) {
            fff_notice(app, "Imported folders", "No imported folders");
        } else {
            app->selection = 0;
            app->scroll = 0;
            app->screen = FffScreenWatchedFolders;
        }
    } else if(setting >= FffSettingRenameCustom1 && setting <= FffSettingRenameCustom4) {
        size_t index = (size_t)(setting - FffSettingRenameCustom1);
        char name[FFF_MAX_CATEGORY_NAME];
        strlcpy(name, app->db.custom_names[index], sizeof(name));
        if(fff_run_text_input(app, "Category name", name, sizeof(name), false) && name[0]) {
            strlcpy(app->db.custom_names[index], name, sizeof(app->db.custom_names[index]));
            fff_save(app);
        }
    } else if(setting == FffSettingBackup) {
        fff_save(app);
        fff_notice(
            app,
            "Backup",
            fff_database_backup(app->storage) ?
                "SD + qFlipper\nbackup created" :
                "Backup failed");
    } else if(setting == FffSettingRestore) {
        if(fff_confirm(app, "Restore backup?", "Current list will\nbe replaced")) {
            fff_notice(
                app,
                "Restore",
                fff_database_restore(app->storage, &app->db) ?
                    "Backup restored" :
                    "No valid backup found");
        }
    } else if(setting == FffSettingRescan) {
        fff_database_refresh_missing(app->storage, &app->db);
        fff_save(app);
        fff_notice(app, "Rescan", "File status updated");
    } else if(setting == FffSettingCleanMissing) {
        fff_database_refresh_missing(app->storage, &app->db);
        size_t missing = 0;
        for(size_t i = 0; i < app->db.count; i++) missing += app->db.entries[i].missing ? 1 : 0;
        if(missing == 0) {
            fff_notice(app, "Cleanup", "No missing files");
        } else if(fff_confirm(app, "Remove missing?", "Only list entries\nwill be removed")) {
            size_t removed = fff_database_cleanup_missing(&app->db);
            fff_save(app);
            char message[48];
            snprintf(message, sizeof(message), "%u entries removed", (unsigned)removed);
            fff_notice(app, "Cleanup", message);
        }
    } else if(setting == FffSettingAbout) {
        fff_notice(
            app,
            "Controls",
            "OK: open file\nHold OK: actions\nBack: previous screen");
    }
}

static void fff_handle_ok(FffApp* app, bool long_press) {
    switch(app->screen) {
    case FffScreenHome:
        if(!long_press) fff_handle_home_ok(app);
        break;
    case FffScreenFiles:
        fff_open_selected_file(app, long_press);
        break;
    case FffScreenActions:
        if(!long_press) fff_handle_action_ok(app);
        break;
    case FffScreenSort:
        if(!long_press && app->selection < FffSortCount) {
            app->db.sort_modes[app->current_category] = (FffSortMode)app->selection;
            fff_save(app);
            app->selection = 0;
            app->scroll = 0;
            app->screen = FffScreenActions;
        }
        break;
    case FffScreenMoveCategory:
        if(!long_press) {
            FffCategory category = (FffCategory)(FffCategorySubGhz + app->selection);
            if(category < FffCategoryCount && app->active_entry_index < app->db.count) {
                app->db.entries[app->active_entry_index].category = category;
                fff_save(app);
                app->selection = 0;
                app->scroll = 0;
                app->screen = FffScreenActions;
            }
        }
        break;
    case FffScreenSettings:
        if(!long_press) fff_handle_setting_ok(app);
        break;
    case FffScreenWatchedFolders:
        if(!long_press && app->selection < app->db.watched_folder_count) {
            char folder_name[FFF_MAX_NAME];
            fff_basename(
                app->db.watched_folders[app->selection],
                folder_name,
                sizeof(folder_name));
            char question[96];
            snprintf(
                question,
                sizeof(question),
                "Remove %s and all\nits shortcuts?",
                folder_name);
            if(fff_confirm(app, "Remove folder?", question)) {
                const size_t removed =
                    fff_database_remove_watched_folder(&app->db, app->selection);
                fff_save(app);
                char result[48];
                snprintf(result, sizeof(result), "%u shortcuts removed", (unsigned)removed);
                fff_notice(app, "Folder removed", result);
                fff_adjust_scroll(app, app->db.watched_folder_count);
            }
        }
        break;
    case FffScreenInfo:
        break;
    }
}

static size_t fff_screen_item_count(FffApp* app) {
    switch(app->screen) {
    case FffScreenHome:
        return HOME_ITEM_COUNT;
    case FffScreenFiles:
        fff_refresh_visible(app);
        return app->visible_count;
    case FffScreenActions:
        return ACTION_ITEM_COUNT;
    case FffScreenSort:
        return FffSortCount;
    case FffScreenMoveCategory:
        return FffCategoryCount - FffCategorySubGhz;
    case FffScreenSettings:
        return SETTINGS_ITEM_COUNT;
    case FffScreenWatchedFolders:
        return app->db.watched_folder_count;
    case FffScreenInfo:
        return 8;
    default:
        return 0;
    }
}

static void fff_navigate(FffApp* app, bool down) {
    if(app->screen == FffScreenInfo) {
        if(down && app->info_scroll + FFF_MAX_VISIBLE_ROWS < 8) app->info_scroll++;
        if(!down && app->info_scroll > 0) app->info_scroll--;
        return;
    }
    size_t count = fff_screen_item_count(app);
    if(count == 0) return;
    if(down) {
        app->selection = (uint16_t)((app->selection + 1) % count);
    } else {
        app->selection = app->selection == 0 ? (uint16_t)(count - 1) : (uint16_t)(app->selection - 1);
    }
    fff_adjust_scroll(app, count);
}

static void fff_go_back(FffApp* app) {
    switch(app->screen) {
    case FffScreenHome:
        app->running = false;
        break;
    case FffScreenFiles:
        app->search_active = false;
        app->search_query[0] = '\0';
        app->selection = app->saved_home_selection;
        app->scroll = 0;
        app->screen = FffScreenHome;
        break;
    case FffScreenActions:
        app->selection = app->saved_file_selection;
        app->scroll = app->saved_file_scroll;
        app->screen = FffScreenFiles;
        break;
    case FffScreenSort:
    case FffScreenMoveCategory:
    case FffScreenInfo:
        app->selection = 0;
        app->scroll = 0;
        app->screen = FffScreenActions;
        break;
    case FffScreenSettings:
        app->selection = app->saved_home_selection;
        app->scroll = 0;
        app->screen = FffScreenHome;
        break;
    case FffScreenWatchedFolders:
        app->selection = FffSettingManageWatched;
        app->scroll = 0;
        app->screen = FffScreenSettings;
        break;
    }
}

static void fff_draw_splash(Canvas* canvas, void* context) {
    UNUSED(context);
    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str_aligned(canvas, 64, 24, AlignCenter, AlignCenter, "Flipper File");
    canvas_draw_str_aligned(canvas, 64, 38, AlignCenter, AlignCenter, "Favorites");
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str_aligned(canvas, 64, 55, AlignCenter, AlignCenter, "Loading files...");
}

static FffApp* fff_app_alloc(void) {
    FffApp* app = malloc(sizeof(FffApp));
    furi_check(app);
    memset(app, 0, sizeof(FffApp));

    app->gui = furi_record_open(RECORD_GUI);
    app->dialogs = furi_record_open(RECORD_DIALOGS);
    app->storage = furi_record_open(RECORD_STORAGE);
    app->queue = furi_message_queue_alloc(8, sizeof(InputEvent));
    app->viewport = view_port_alloc();
    app->screen = FffScreenHome;
    app->running = true;

    view_port_draw_callback_set(app->viewport, fff_draw_splash, app);
    view_port_input_callback_set(app->viewport, fff_input_callback, app);
    gui_add_view_port(app->gui, app->viewport, GuiLayerFullscreen);
    view_port_update(app->viewport);

    fff_database_load(app->storage, &app->db);
    fff_database_refresh_missing(app->storage, &app->db);
    if(fff_database_sync_watched_folders(app->storage, &app->db) > 0) {
        fff_database_save(app->storage, &app->db);
    }

    furi_delay_ms(1000);
    view_port_draw_callback_set(app->viewport, fff_draw_callback, app);
    view_port_update(app->viewport);
    return app;
}

static void fff_app_free(FffApp* app) {
    if(!app) return;
    gui_remove_view_port(app->gui, app->viewport);
    view_port_free(app->viewport);
    furi_message_queue_free(app->queue);
    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_DIALOGS);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t flipper_file_favorites_app(void* p) {
    UNUSED(p);
    FffApp* app = fff_app_alloc();

    while(app->running) {
        InputEvent event;
        if(furi_message_queue_get(app->queue, &event, FuriWaitForever) != FuriStatusOk) continue;

        const bool short_or_repeat = event.type == InputTypeShort || event.type == InputTypeRepeat;
        if(short_or_repeat && event.key == InputKeyUp) {
            fff_navigate(app, false);
        } else if(short_or_repeat && event.key == InputKeyDown) {
            fff_navigate(app, true);
        } else if(event.type == InputTypeShort && event.key == InputKeyBack) {
            fff_go_back(app);
        } else if(event.key == InputKeyOk && event.type == InputTypeShort) {
            fff_handle_ok(app, false);
        } else if(event.key == InputKeyOk && event.type == InputTypeLong) {
            fff_handle_ok(app, true);
        }
        view_port_update(app->viewport);
    }

    if(!app->launch_queued) fff_save(app);
    fff_app_free(app);
    return 0;
}
