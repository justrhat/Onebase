#include "onebase/storage/table/tuple.h"
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>
#include "onebase/catalog/schema.h"
#include "onebase/type/type_id.h"

namespace onebase {

Tuple::Tuple(std::vector<Value> values) : values_(std::move(values)) {
  for (const auto &val : values_) {
    auto old_size = data_.size();
    auto val_size = val.GetSerializedSize();
    data_.resize(old_size + val_size);
    val.SerializeTo(data_.data() + old_size);
  }
}

auto Tuple::GetValue(uint32_t column_idx) const -> Value {
  if (column_idx < values_.size()) {
    return values_[column_idx];
  }
  return Value();
}

auto Tuple::GetValue(const Schema *schema, uint32_t column_idx) const -> Value {
  if (schema == nullptr || column_idx >= schema->GetColumnCount()) {
    return Value();
  }
  // Rows built from std::vector<Value> (utility, projection, join buffers): layout matches values_,
  // while Schema offsets for multiple VARCHAR columns do not match concatenated SerializeTo layout.
  if (column_idx < values_.size() && values_.size() == schema->GetColumnCount()) {
    return values_[column_idx];
  }

  const auto &column = schema->GetColumn(column_idx);

  if (column.IsInlined()) {
    const uint32_t need = column.GetOffset() + column.GetFixedLength();
    if (data_.size() >= need) {
      return Value::DeserializeFrom(data_.data() + column.GetOffset(), column.GetType());
    }
  } else if (column.GetType() == TypeId::VARCHAR) {
    const uint32_t off = column.GetOffset();
    constexpr uint32_t kLenField = sizeof(uint32_t);
    if (data_.size() >= off + kLenField) {
      uint32_t slen = 0;
      std::memcpy(&slen, data_.data() + off, kLenField);
      const uint32_t max_sl = column.GetVariableLength();
      if (slen <= max_sl && data_.size() >= off + kLenField + slen) {
        return Value(TypeId::VARCHAR,
                     std::string(data_.data() + off + kLenField, static_cast<size_t>(slen)));
      }
    }
  }

  if (column_idx < values_.size()) {
    return values_[column_idx];
  }
  return Value();
}

auto Tuple::TryGetInlinedInteger(const Schema *schema, uint32_t column_idx) const -> std::optional<int32_t> {
  if (schema == nullptr || column_idx >= schema->GetColumnCount()) {
    return std::nullopt;
  }
  const auto &column = schema->GetColumn(column_idx);
  if (column.GetType() != TypeId::INTEGER || !column.IsInlined()) {
    return std::nullopt;
  }
  const uint32_t need = column.GetOffset() + column.GetFixedLength();
  if (data_.size() < need) {
    return std::nullopt;
  }
  return *reinterpret_cast<const int32_t *>(data_.data() + column.GetOffset());
}

auto Tuple::RebuildFromPhysicalData(const Schema &physical_schema) const -> Tuple {
  if (physical_schema.GetColumnCount() == 0) {
    return *this;
  }
  std::vector<Value> vals;
  vals.reserve(physical_schema.GetColumnCount());
  const char *d = data_.data();
  const uint32_t len = static_cast<uint32_t>(data_.size());
  for (uint32_t i = 0; i < physical_schema.GetColumnCount(); ++i) {
    const auto &c = physical_schema.GetColumn(i);
    if (c.IsInlined()) {
      const uint32_t need = c.GetOffset() + c.GetFixedLength();
      if (len < need) {
        return *this;
      }
      vals.push_back(Value::DeserializeFrom(d + c.GetOffset(), c.GetType()));
    } else if (c.GetType() == TypeId::VARCHAR) {
      const uint32_t off = c.GetOffset();
      constexpr uint32_t kLenField = sizeof(uint32_t);
      if (len < off + kLenField) {
        return *this;
      }
      uint32_t slen = 0;
      std::memcpy(&slen, d + off, kLenField);
      const uint32_t max_sl = c.GetVariableLength();
      if (slen > max_sl || len < off + kLenField + slen) {
        return *this;
      }
      vals.emplace_back(TypeId::VARCHAR, std::string(d + off + kLenField, static_cast<size_t>(slen)));
    } else {
      return *this;
    }
  }
  Tuple out(std::move(vals));
  out.SetRID(rid_);
  return out;
}

auto Tuple::ToString() const -> std::string {
  std::ostringstream os;
  os << "(";
  for (size_t i = 0; i < values_.size(); ++i) {
    if (i > 0) { os << ", "; }
    os << values_[i].ToString();
  }
  os << ")";
  return os.str();
}

void Tuple::SerializeTo(char *dest) const {
  std::memcpy(dest, data_.data(), data_.size());
}

void Tuple::DeserializeFrom(const char *src, uint32_t size) {
  values_.clear();
  data_.resize(size);
  std::memcpy(data_.data(), src, size);
}

}  // namespace onebase
