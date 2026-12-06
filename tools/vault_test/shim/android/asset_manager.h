/* Host shim (tools/vault_test only): the Android asset API over plain files. */
#ifndef SHIM_ASSET_MANAGER_H
#define SHIM_ASSET_MANAGER_H
#include <sys/types.h>
typedef struct AAssetManager AAssetManager;
typedef struct AAsset AAsset;
enum { AASSET_MODE_UNKNOWN = 0, AASSET_MODE_RANDOM = 1, AASSET_MODE_STREAMING = 2, AASSET_MODE_BUFFER = 3 };
AAsset     *AAssetManager_open(AAssetManager *mgr, const char *filename, int mode);
const void *AAsset_getBuffer(AAsset *a);
off_t       AAsset_getLength(AAsset *a);
int         AAsset_isAllocated(AAsset *a);
void        AAsset_close(AAsset *a);
#endif
