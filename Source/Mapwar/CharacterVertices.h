#pragma once
#include "Async/ParallelFor.h"
#include "HAL/IConsoleManager.h"

namespace runner {
extern TAutoConsoleVariable<int32> ParallelVertices;

// Each worker owns a contiguous range. Keep small attachments on the caller and
// finish all writes before cloth fitting or the procedural mesh upload.
template<typename Operation>
void updateVertices(int32 count,const Operation& update) {
    constexpr int32 batchSize=1024;
    if (count<=batchSize || !ParallelVertices.GetValueOnAnyThread()) {
        for (int32 i=0;i<count;++i) update(i);
        return;
    }
    ParallelFor(FMath::DivideAndRoundUp(count,batchSize),[&](int32 batch) {
        const int32 end=FMath::Min((batch+1)*batchSize,count);
        for (int32 i=batch*batchSize;i<end;++i) update(i);
    });
}
}
