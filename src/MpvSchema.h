#pragma once

#include "MpvWrapper.h"

#include <string>
#include <vector>

// Runtime schema discovery for the MPV menu (plan step 7).
//
// MpvSchema queries command-list / property-list / option-list /
// input-bindings with MPV_FORMAT_NODE via MpvWrapper::getPropertyNode()
// and caches the parsed results in std::vector structs. No command or
// property names are hard-coded. Call refresh() on menu open to re-query
// (cheap, no file I/O); the cached vectors are left untouched if a query
// fails.
class MpvSchema
{
public:
  struct CommandArg
  {
    std::string name;
    std::string type; // e.g. "string", "int", "double", "flag", "byte"
    bool optional = false;
    bool vararg = false;
  };

  struct Command
  {
    std::string name;
    std::vector<CommandArg> args;
  };

  struct Binding
  {
    std::string key;
    std::string cmd;
    std::string comment;
  };

  // Result of filter(query): the cached entries whose name (or, for
  // bindings, key/cmd) contains query as a case-insensitive substring.
  // An empty query matches everything.
  struct FilterResult
  {
    std::vector<Command> commands;
    std::vector<std::string> properties;
    std::vector<std::string> options;
    std::vector<Binding> bindings;
  };

  explicit MpvSchema(MpvWrapper &wrapper);

  // Re-query all four lists. Returns true only if every query succeeded;
  // each list is replaced only when its own query succeeds.
  bool refresh();

  const std::vector<Command> &commands() const { return m_commands; }
  const std::vector<std::string> &properties() const { return m_properties; }
  const std::vector<std::string> &options() const { return m_options; }
  const std::vector<Binding> &bindings() const { return m_bindings; }

  // Category of a name: the part before the first '-', or the whole name
  // when there is no '-'. E.g. "audio-volume" -> "audio", "pause" -> "pause".
  static std::string categoryOf(std::string const &name);

  // Case-insensitive substring match: does name contain query?
  static bool matches(std::string const &name, std::string const &query);

  // Filter all cached lists by a case-insensitive substring query.
  FilterResult filter(std::string const &query) const;

private:
  bool refreshCommands();
  bool refreshProperties();
  bool refreshOptions();
  bool refreshBindings();

  MpvWrapper &m_wrapper;
  std::vector<Command> m_commands;
  std::vector<std::string> m_properties;
  std::vector<std::string> m_options;
  std::vector<Binding> m_bindings;
};
