#pragma once
#include "native.h"
#include "compare.h"

// Layers belong to the editor's container. The caller must clear them
// before destroying the view. Move and resize never allocate pixel data.
typedef struct {
    Obj layer[2],edge;
    int width,height;
} WdProof;

bool wd_proof_show(WdProof *view,Obj container,const WdComparison *pair);
void wd_proof_move(WdProof *view,Extent viewport,double amount,double native_scale);
void wd_proof_clear(WdProof *view);
