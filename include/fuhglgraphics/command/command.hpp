#pragma once

/// @file command.hpp
/// @brief Phase 7 — core command system (Qt-free). Every editor / MCP / AI state change
/// goes through a `Command`: validate -> execute -> push onto a `CommandStack`, which
/// owns the undo/redo history and the log. This is the seam the whole `AI -> MCP ->
/// Command -> Engine` pipeline (phases 10/11) and the editor 2.0 (phase 14) plug into;
/// the concrete command sets live next to their subsystems (e.g. command/scene_commands.hpp).

#include <fuhglgraphics/io/json.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fuhglgraphics::command {

/// @brief One edit of the engine state. Editors, MCP and AI all express changes as
/// commands, so they share undo/redo, validation, logging and replay for free.
class Command {
public:
    virtual ~Command() = default;

    /// @brief Stable command identifier (used by the log, the MCP tool surface and
    /// the JSON replay format), e.g. "createNode", "setTransform".
    virtual std::string name() const = 0;

    /// @brief Applies the edit. False + `err` on failure (the stack does not push a
    /// failed command). Idempotent-friendly: executing an already-applied edit is fine.
    virtual bool execute(std::string* err = nullptr) = 0;

    /// @brief Restores the state as it was directly before execute() ran.
    virtual void undo() = 0;

    /// @brief Re-applies the edit after undo(); defaults to execute().
    virtual bool redo() { return execute(); }

    /// @brief Cheap precondition check before execute() is attempted. False + `err`
    /// when the command cannot apply to the current state (the stack rejects it).
    virtual bool validate(std::string* err = nullptr) const;

    /// @brief Serializes the command for the replay format; false when this command
    /// kind is not serializable. The `cmd` member carries name().
    virtual bool toJson(io::Json& out) const;
};

/// @brief Generic command built from two lambdas (port of the asset creator's
/// LambdaCommand): `redoFn` applies, `undoFn` restores, `validateFn` optionally gates.
class LambdaCommand : public Command {
public:
    LambdaCommand(std::string name, std::function<bool(std::string*)> redoFn,
                  std::function<void()> undoFn, std::function<bool(std::string*)> validateFn = {})
        : name_(std::move(name)), redoFn_(std::move(redoFn)), undoFn_(std::move(undoFn)),
          validateFn_(std::move(validateFn)) {}

    std::string name() const override { return name_; }
    bool execute(std::string* err = nullptr) override {
        return redoFn_ ? redoFn_(err) : false;
    }
    void undo() override { if (undoFn_) undoFn_(); }
    bool validate(std::string* err = nullptr) const override {
        return validateFn_ ? validateFn_(err) : true;
    }

private:
    std::string name_;
    std::function<bool(std::string*)> redoFn_;
    std::function<void()> undoFn_;
    std::function<bool(std::string*)> validateFn_;
};

/// @brief One executed (or rejected) command in the stack's log.
struct LogEntry {
    enum class Action { Execute, Undo, Redo };
    std::uint64_t sequence = 0; ///< stack-wide monotonic counter
    std::string command;        ///< Command::name()
    Action action = Action::Execute;
    bool ok = false;
    std::string err;            ///< failure reason (empty when ok)
};

/// @brief The undo/redo history + the log. All state changes funnel through execute();
/// the stack validates, applies, records and bounds the history.
class CommandStack {
public:
    CommandStack() = default;
    ~CommandStack() = default;
    CommandStack(const CommandStack&) = delete;
    CommandStack& operator=(const CommandStack&) = delete;

    /// @brief Validates, executes and pushes `cmd` (dropping the redo tail). False +
    /// `err` when validation or execution fails; nothing is pushed then.
    bool execute(std::unique_ptr<Command> cmd, std::string* err = nullptr);

    /// @brief Undoes the last executed command. False when the stack is empty.
    bool undo(std::string* err = nullptr);

    /// @brief Redoes the most recently undone command. False when there is none.
    bool redo(std::string* err = nullptr);

    bool canUndo() const { return next_ > 0; }
    bool canRedo() const { return next_ < history_.size(); }
    std::size_t depth() const { return next_; } ///< number of undoable commands

    /// @brief Bounds the undo depth (0 = unbounded); the oldest entries drop.
    void setLimit(std::size_t maxDepth);
    std::size_t limit() const { return limit_; }

    void clear();

    /// @brief Execution/undo/redo log (bounded: see setLogLimit). Read-only access for
    /// UI logs and tests; log entries are appended even for rejected commands.
    const std::vector<LogEntry>& log() const { return log_; }
    /// @brief Bounds the log (default kLogLimit); the oldest entries drop.
    void setLogLimit(std::size_t maxEntries);
    void clearLog() { log_.clear(); sequence_ = 0; }

    /// @brief The currently applied commands ([0, depth)) as JSON replay records — the
    /// reproducible edit log. Non-serializable commands (toJson() = false, e.g. ad-hoc
    /// LambdaCommands) are skipped: their edits cannot be replayed.
    std::vector<io::Json> replayLog() const {
        std::vector<io::Json> records;
        records.reserve(next_);
        for (std::size_t i = 0; i < next_; ++i) {
            io::Json record;
            if (history_[i]->toJson(record)) records.push_back(std::move(record));
        }
        return records;
    }

    static constexpr std::size_t kLogLimit = 1024; ///< default log bound (entries)

private:
    void pushLog(const Command& cmd, LogEntry::Action action, bool ok, const std::string& err);
    void trimHistory(); ///< drops the oldest entries beyond the limit

    std::vector<std::unique_ptr<Command>> history_; ///< [0, next_) executed, [next_, end) redoable
    std::size_t next_ = 0;
    std::size_t limit_ = 0;               ///< 0 = unbounded undo depth
    std::vector<LogEntry> log_;
    std::size_t logLimit_ = kLogLimit;
    std::uint64_t sequence_ = 0;
};

} // namespace fuhglgraphics::command
