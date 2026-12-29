#pragma once
#include <objbase.h>
#define WD_RELEASE_COM(p) do { if ((p) != nullptr) { (p)->lpVtbl->Release(p); (p)=nullptr; } } while (0)
#define WD_TRY(call) do { hr=(call); if (FAILED(hr)) goto cleanup; } while (0)
#define WD_REQUIRE(test,code) do { if (!(test)) { hr=(code); goto cleanup; } } while (0)
