// The runner of jobs::ParallelFor over a JobSystem pool: the chunks are claimed one by one by as many workers as there are
// chunks to share (at most the pool's size) and by the calling thread; the call returns when the last chunk is done.
#pragma once
#include "jobs/JobSystem.h"
#include "jobs/ParallelFor.h"

namespace jobs {

// Makes `pool` the pool behind ParallelFor; null takes it away (every ParallelFor then runs in order on its caller).
// The pool must outlive its use: take it away before the pool goes.
void SetParallelPool(JobSystem* pool);

}  // namespace jobs
