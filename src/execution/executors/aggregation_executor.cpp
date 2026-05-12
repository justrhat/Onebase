#include "onebase/execution/executors/aggregation_executor.h"

#include <sstream>
#include <unordered_map>

#include "onebase/execution/plans/plan_nodes.h"
#include "onebase/type/type_id.h"
#include "onebase/type/value.h"

namespace onebase {

namespace {

auto MakeGroupKey(const Tuple &tuple, const Schema &schema,
                  const std::vector<AbstractExpressionRef> &group_bys) -> std::string {
  std::ostringstream os;
  for (size_t i = 0; i < group_bys.size(); ++i) {
    if (i != 0) {
      os << '|';
    }
    os << group_bys[i]->Evaluate(&tuple, &schema).ToString();
  }
  return os.str();
}

struct AggSlot {
  int64_t count_star{0};
  int64_t count_non_null{0};
  int64_t sum{0};
  bool sum_valid{false};
  int32_t min_v{0};
  bool min_valid{false};
  int32_t max_v{0};
  bool max_valid{false};
};

struct GroupRow {
  std::vector<Value> group_vals;
  std::vector<AggSlot> slots;
};

}  // namespace

AggregationExecutor::AggregationExecutor(ExecutorContext *exec_ctx, const AggregationPlanNode *plan,
                                         std::unique_ptr<AbstractExecutor> child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

void AggregationExecutor::Init() {
  result_tuples_.clear();
  cursor_ = 0;

  if (child_executor_ == nullptr) {
    return;
  }

  const auto &group_bys = plan_->GetGroupBys();
  const auto &aggregates = plan_->GetAggregates();
  const auto &agg_types = plan_->GetAggregateTypes();
  const Schema &child_schema = child_executor_->GetOutputSchema();

  child_executor_->Init();

  const bool has_group_by = !group_bys.empty();
  std::unordered_map<std::string, GroupRow> groups;

  Tuple row;
  RID rid;
  while (child_executor_->Next(&row, &rid)) {
    const std::string key = has_group_by ? MakeGroupKey(row, child_schema, group_bys) : "";

    auto it = groups.find(key);
    if (it == groups.end()) {
      GroupRow gr;
      gr.group_vals.reserve(group_bys.size());
      for (const auto &gb : group_bys) {
        gr.group_vals.push_back(gb->Evaluate(&row, &child_schema));
      }
      gr.slots.resize(aggregates.size());
      it = groups.emplace(key, std::move(gr)).first;
    }

    GroupRow &gr = it->second;
    for (size_t i = 0; i < aggregates.size(); ++i) {
      AggSlot &slot = gr.slots[i];
      switch (agg_types[i]) {
        case AggregationType::CountStarAggregate:
          slot.count_star++;
          break;
        case AggregationType::CountAggregate: {
          const Value v = aggregates[i]->Evaluate(&row, &child_schema);
          if (!v.IsNull()) {
            slot.count_non_null++;
          }
          break;
        }
        case AggregationType::SumAggregate: {
          const Value v = aggregates[i]->Evaluate(&row, &child_schema);
          if (!v.IsNull() && v.GetTypeId() == TypeId::INTEGER) {
            if (!slot.sum_valid) {
              slot.sum = 0;
              slot.sum_valid = true;
            }
            slot.sum += static_cast<int64_t>(v.GetAsInteger());
          }
          break;
        }
        case AggregationType::MinAggregate: {
          const Value v = aggregates[i]->Evaluate(&row, &child_schema);
          if (!v.IsNull() && v.GetTypeId() == TypeId::INTEGER) {
            const int32_t x = v.GetAsInteger();
            if (!slot.min_valid || x < slot.min_v) {
              slot.min_v = x;
              slot.min_valid = true;
            }
          }
          break;
        }
        case AggregationType::MaxAggregate: {
          const Value v = aggregates[i]->Evaluate(&row, &child_schema);
          if (!v.IsNull() && v.GetTypeId() == TypeId::INTEGER) {
            const int32_t x = v.GetAsInteger();
            if (!slot.max_valid || x > slot.max_v) {
              slot.max_v = x;
              slot.max_valid = true;
            }
          }
          break;
        }
      }
    }
  }

  if (groups.empty() && !has_group_by) {
    std::vector<Value> out_vals;
    out_vals.reserve(group_bys.size() + aggregates.size());
    for (size_t i = 0; i < aggregates.size(); ++i) {
      switch (agg_types[i]) {
        case AggregationType::CountStarAggregate:
        case AggregationType::CountAggregate:
          out_vals.emplace_back(TypeId::INTEGER, 0);
          break;
        case AggregationType::SumAggregate:
        case AggregationType::MinAggregate:
        case AggregationType::MaxAggregate:
          out_vals.emplace_back(TypeId::INTEGER);
          break;
      }
    }
    result_tuples_.emplace_back(std::move(out_vals));
    return;
  }

  for (auto &entry : groups) {
    GroupRow &gr = entry.second;
    std::vector<Value> out_vals;
    out_vals.reserve(gr.group_vals.size() + gr.slots.size());
    for (const auto &gv : gr.group_vals) {
      out_vals.push_back(gv);
    }
    for (size_t i = 0; i < gr.slots.size(); ++i) {
      const AggSlot &slot = gr.slots[i];
      switch (agg_types[i]) {
        case AggregationType::CountStarAggregate:
          out_vals.emplace_back(TypeId::INTEGER, static_cast<int32_t>(slot.count_star));
          break;
        case AggregationType::CountAggregate:
          out_vals.emplace_back(TypeId::INTEGER, static_cast<int32_t>(slot.count_non_null));
          break;
        case AggregationType::SumAggregate:
          if (slot.sum_valid) {
            out_vals.emplace_back(TypeId::INTEGER, static_cast<int32_t>(slot.sum));
          } else {
            out_vals.emplace_back(TypeId::INTEGER);
          }
          break;
        case AggregationType::MinAggregate:
          if (slot.min_valid) {
            out_vals.emplace_back(TypeId::INTEGER, slot.min_v);
          } else {
            out_vals.emplace_back(TypeId::INTEGER);
          }
          break;
        case AggregationType::MaxAggregate:
          if (slot.max_valid) {
            out_vals.emplace_back(TypeId::INTEGER, slot.max_v);
          } else {
            out_vals.emplace_back(TypeId::INTEGER);
          }
          break;
      }
    }
    result_tuples_.emplace_back(std::move(out_vals));
  }
}

auto AggregationExecutor::Next(Tuple *tuple, RID *rid) -> bool {
  if (cursor_ >= result_tuples_.size()) {
    return false;
  }
  *tuple = result_tuples_[cursor_++];
  return true;
}

}  // namespace onebase
