#include "fff_launch.h"

#include <loader/loader.h>
#include <storage/storage.h>

bool fff_launch_entry_deferred(FffEntry* entry) {
    if(!entry || entry->missing) return false;
    const char* launcher = fff_launcher_for_entry(entry);
    if(!launcher) return false;

    Loader* loader = furi_record_open(RECORD_LOADER);
    loader_enqueue_launch(loader, launcher, entry->path, LoaderDeferredLaunchFlagGui);
    furi_record_close(RECORD_LOADER);
    return true;
}
