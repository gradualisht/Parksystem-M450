#include "EventLog.h"

#include "ParkProtocol.h"

EventLog::EventLog(size_t maxLines) : maxLines_(maxLines) {}

void EventLog::add(const std::string &line) {
  lines_.push_back(line);
  if (lines_.size() > maxLines_) {
    lines_.erase(lines_.begin());
  }
}

void EventLog::clear() { lines_.clear(); }

void EventLog::anonymize(const std::string &id) {
  for (size_t i = 0; i < lines_.size(); i++) {
    lines_[i] = maskIdInLogLine(lines_[i], id);
  }
}

const std::vector<std::string> &EventLog::lines() const { return lines_; }
