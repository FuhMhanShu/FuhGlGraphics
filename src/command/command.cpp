/// @file command.cpp
/// @brief Phase 7 — implementation of the core command stack (see the header).

#include <fuhglgraphics/command/command.hpp>

namespace fuhglgraphics::command {

bool Command::validate(std::string* err) const {
    (void)err;
    return true;
}

bool Command::toJson(io::Json& out) const {
    (void)out;
    return false;
}

bool CommandStack::execute(std::unique_ptr<Command> cmd, std::string* err) {
    if (!cmd) {
        if (err) *err = "command: null command";
        return false;
    }
    std::string fail;
    if (!cmd->validate(&fail)) {
        pushLog(*cmd, LogEntry::Action::Execute, false, fail);
        if (err) *err = fail;
        return false;
    }
    if (!cmd->execute(&fail)) {
        pushLog(*cmd, LogEntry::Action::Execute, false, fail);
        if (err) *err = fail;
        return false;
    }
    pushLog(*cmd, LogEntry::Action::Execute, true, {});
    // drop the redo tail: a new edit invalidates the redo history
    history_.resize(next_);
    history_.push_back(std::move(cmd));
    ++next_;
    trimHistory();
    return true;
}

bool CommandStack::undo(std::string* err) {
    if (next_ == 0) {
        if (err) *err = "command: nothing to undo";
        return false;
    }
    --next_;
    history_[next_]->undo();
    pushLog(*history_[next_], LogEntry::Action::Undo, true, {});
    return true;
}

bool CommandStack::redo(std::string* err) {
    if (next_ >= history_.size()) {
        if (err) *err = "command: nothing to redo";
        return false;
    }
    if (!history_[next_]->redo()) {
        if (err) *err = "command: redo of '" + history_[next_]->name() + "' failed";
        pushLog(*history_[next_], LogEntry::Action::Redo, false, *err);
        return false;
    }
    pushLog(*history_[next_], LogEntry::Action::Redo, true, {});
    ++next_;
    return true;
}

void CommandStack::setLimit(std::size_t maxDepth) {
    limit_ = maxDepth;
    trimHistory();
}

void CommandStack::trimHistory() {
    if (limit_ == 0 || history_.size() <= limit_) return;
    const std::size_t drop = history_.size() - limit_;
    history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(drop));
    next_ = next_ > drop ? next_ - drop : 0;
}

void CommandStack::setLogLimit(std::size_t maxEntries) {
    logLimit_ = maxEntries;
    if (logLimit_ > 0 && log_.size() > logLimit_)
        log_.erase(log_.begin(), log_.begin() + static_cast<std::ptrdiff_t>(log_.size() - logLimit_));
}

void CommandStack::pushLog(const Command& cmd, LogEntry::Action action, bool ok,
                           const std::string& err) {
    if (logLimit_ == 0) return;
    LogEntry entry;
    entry.sequence = sequence_++;
    entry.command = cmd.name();
    entry.action = action;
    entry.ok = ok;
    entry.err = err;
    log_.push_back(std::move(entry));
    if (log_.size() > logLimit_)
        log_.erase(log_.begin(), log_.begin() + static_cast<std::ptrdiff_t>(log_.size() - logLimit_));
}

void CommandStack::clear() {
    history_.clear();
    next_ = 0;
}

} // namespace fuhglgraphics::command
