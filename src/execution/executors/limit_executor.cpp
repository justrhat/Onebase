#include "onebase/execution/executors/limit_executor.h"

namespace onebase {

LimitExecutor::LimitExecutor(ExecutorContext *exec_ctx, const LimitPlanNode *plan,
                             std::unique_ptr<AbstractExecutor> child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

void LimitExecutor::Init() {
  count_ = 0;
  if (child_executor_ != nullptr) {
    child_executor_->Init();
  }
}

auto LimitExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if (child_executor_ == nullptr || count_ >= plan_->GetLimit()) {
    return false;
  }
  if (!child_executor_->Next(tuple, rid)) {
    return false;
  }
  ++count_;
  return true;
}

}  // namespace onebase
