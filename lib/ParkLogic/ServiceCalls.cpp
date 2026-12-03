#include "ServiceCalls.h"

const char *callStateName(CallState state) {
  switch (state) {
    case CALL_PENDING:
      return "pending";
    case CALL_APPROVED:
      return "approved";
    case CALL_REJECTED:
      return "rejected";
  }
  return "rejected";
}

ServiceCalls::ServiceCalls(size_t maxEntries) : maxEntries_(maxEntries), nextNo_(1) {}

ServiceCall ServiceCalls::create(bool outbound, uint32_t nowMs) {
  ServiceCall call;
  call.no = nextNo_++;
  call.outbound = outbound;
  call.createdMs = nowMs;
  calls_.push_back(call);
  if (calls_.size() > maxEntries_) {
    calls_.erase(calls_.begin());
  }
  return call;
}

ServiceCall *ServiceCalls::find(uint32_t no) {
  for (size_t i = 0; i < calls_.size(); i++) {
    if (calls_[i].no == no) {
      return &calls_[i];
    }
  }
  return NULL;
}

const std::vector<ServiceCall> &ServiceCalls::all() const { return calls_; }

void ServiceCalls::clear() {
  calls_.clear();
  nextNo_ = 1;
}
