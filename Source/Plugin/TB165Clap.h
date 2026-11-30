// TB165Clap.h
// The three entry functions clap-wrapper links into every format.

#pragma once

bool tb165_entry_init (const char* pluginPath);
void tb165_entry_deinit();
const void* tb165_entry_get_factory (const char* factoryId);
