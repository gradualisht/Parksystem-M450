#include "LineBuffer.h"

LineBuffer::LineBuffer(size_t maxLength) : maxLength_(maxLength) {}

bool LineBuffer::push(char c) {
  if (c == '\n' || c == '\r') {
    return !pending_.empty();
  }
  if (pending_.size() < maxLength_) {
    pending_ += c;
  }
  return false;
}

char *LineBuffer::take() {
  taken_ = pending_;
  pending_.clear();
  return &taken_[0];
}
