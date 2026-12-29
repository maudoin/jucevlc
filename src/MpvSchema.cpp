#include "MpvSchema.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace
{
  // Read a string field from a NODE_MAP entry by key. Returns false when
  // the key is absent or the value is not a string.
  bool mapString(mpv_node const &entry, const char *key, std::string &out)
  {
    if (entry.format != MPV_FORMAT_NODE_MAP || entry.u.list == nullptr)
      return false;
    for (int i = 0; i < entry.u.list->num; ++i)
    {
      if (entry.u.list->keys != nullptr && entry.u.list->keys[i] != nullptr &&
          std::strcmp(entry.u.list->keys[i], key) == 0 &&
          entry.u.list->values[i].format == MPV_FORMAT_STRING &&
          entry.u.list->values[i].u.string != nullptr)
      {
        out = entry.u.list->values[i].u.string;
        return true;
      }
    }
    return false;
  }

  // Read a flag field from a NODE_MAP entry by key. Returns false when
  // the key is absent or the value is not a flag.
  bool mapFlag(mpv_node const &entry, const char *key, bool &out)
  {
    if (entry.format != MPV_FORMAT_NODE_MAP || entry.u.list == nullptr)
      return false;
    for (int i = 0; i < entry.u.list->num; ++i)
    {
      if (entry.u.list->keys != nullptr && entry.u.list->keys[i] != nullptr &&
          std::strcmp(entry.u.list->keys[i], key) == 0 &&
          entry.u.list->values[i].format == MPV_FORMAT_FLAG)
      {
        out = entry.u.list->values[i].u.flag != 0;
        return true;
      }
    }
    return false;
  }

  // Find a field of a NODE_MAP entry by key, regardless of format.
  bool mapFind(mpv_node const &entry, const char *key, mpv_node const *&out)
  {
    if (entry.format != MPV_FORMAT_NODE_MAP || entry.u.list == nullptr)
      return false;
    for (int i = 0; i < entry.u.list->num; ++i)
    {
      if (entry.u.list->keys != nullptr && entry.u.list->keys[i] != nullptr &&
          std::strcmp(entry.u.list->keys[i], key) == 0)
      {
        out = &entry.u.list->values[i];
        return true;
      }
    }
    return false;
  }

  // Parse one command-list entry (a NODE_MAP with "name" and an "args"
  // NODE_ARRAY of NODE_MAPs). Returns false when the entry has no name.
  bool parseCommand(mpv_node const &entry, MpvSchema::Command &cmd)
  {
    if (!mapString(entry, "name", cmd.name))
      return false;
    mpv_node const *argsNode = nullptr;
    if (mapFind(entry, "args", argsNode) && argsNode->format == MPV_FORMAT_NODE_ARRAY &&
        argsNode->u.list != nullptr)
    {
      for (int i = 0; i < argsNode->u.list->num; ++i)
      {
        MpvSchema::CommandArg arg;
        if (mapString(argsNode->u.list->values[i], "name", arg.name))
        {
          mapString(argsNode->u.list->values[i], "type", arg.type);
          mapFlag(argsNode->u.list->values[i], "optional", arg.optional);
          mapFlag(argsNode->u.list->values[i], "vararg", arg.vararg);
          cmd.args.emplace_back(std::move(arg));
        }
      }
    }
    return true;
  }

  // Parse one input-bindings entry (a NODE_MAP with key/cmd/comment).
  void parseBinding(mpv_node const &entry, MpvSchema::Binding &binding)
  {
    mapString(entry, "key", binding.key);
    mapString(entry, "cmd", binding.cmd);
    mapString(entry, "comment", binding.comment);
  }

  // Lower-case a copy of s (ASCII only; names/queries are ASCII in practice).
  std::string lower(std::string const &s)
  {
    std::string result = s;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
  }
}

MpvSchema::MpvSchema(MpvWrapper &wrapper)
  : m_wrapper(wrapper)
{
}

bool MpvSchema::refresh()
{
  bool ok = true;
  ok = refreshCommands() && ok;
  ok = refreshProperties() && ok;
  ok = refreshOptions() && ok;
  ok = refreshBindings() && ok;
  return ok;
}

bool MpvSchema::refreshCommands()
{
  mpv_node node{};
  if (m_wrapper.getPropertyNode("command-list", &node) < 0)
    return false;
  std::vector<Command> parsed;
  if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list != nullptr)
  {
    parsed.reserve(node.u.list->num);
    for (int i = 0; i < node.u.list->num; ++i)
    {
      Command cmd;
      if (parseCommand(node.u.list->values[i], cmd))
        parsed.emplace_back(std::move(cmd));
    }
  }
  mpv_free_node_contents(&node);
  m_commands = std::move(parsed);
  return true;
}

bool MpvSchema::refreshProperties()
{
  mpv_node node{};
  if (m_wrapper.getPropertyNode("property-list", &node) < 0)
    return false;
  std::vector<std::string> parsed;
  if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list != nullptr)
  {
    parsed.reserve(node.u.list->num);
    for (int i = 0; i < node.u.list->num; ++i)
    {
      if (node.u.list->values[i].format == MPV_FORMAT_STRING &&
          node.u.list->values[i].u.string != nullptr)
        parsed.emplace_back(node.u.list->values[i].u.string);
    }
  }
  mpv_free_node_contents(&node);
  m_properties = std::move(parsed);
  return true;
}

bool MpvSchema::refreshOptions()
{
  mpv_node node{};
  if (m_wrapper.getPropertyNode("option-list", &node) < 0)
    return false;
  std::vector<std::string> parsed;
  if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list != nullptr)
  {
    parsed.reserve(node.u.list->num);
    for (int i = 0; i < node.u.list->num; ++i)
    {
      if (node.u.list->values[i].format == MPV_FORMAT_STRING &&
          node.u.list->values[i].u.string != nullptr)
        parsed.emplace_back(node.u.list->values[i].u.string);
    }
  }
  mpv_free_node_contents(&node);
  m_options = std::move(parsed);
  return true;
}

bool MpvSchema::refreshBindings()
{
  mpv_node node{};
  if (m_wrapper.getPropertyNode("input-bindings", &node) < 0)
    return false;
  std::vector<Binding> parsed;
  if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list != nullptr)
  {
    parsed.reserve(node.u.list->num);
    for (int i = 0; i < node.u.list->num; ++i)
    {
      Binding binding;
      parseBinding(node.u.list->values[i], binding);
      parsed.emplace_back(std::move(binding));
    }
  }
  mpv_free_node_contents(&node);
  m_bindings = std::move(parsed);
  return true;
}

std::string MpvSchema::categoryOf(std::string const &name)
{
  std::size_t dash = name.find('-');
  return dash == std::string::npos ? name : name.substr(0, dash);
}

bool MpvSchema::matches(std::string const &name, std::string const &query)
{
  if (query.empty())
    return true;
  return lower(name).find(lower(query)) != std::string::npos;
}

MpvSchema::FilterResult MpvSchema::filter(std::string const &query) const
{
  FilterResult result;
  for (auto const &cmd : m_commands)
    if (matches(cmd.name, query))
      result.commands.emplace_back(cmd);
  for (auto const &name : m_properties)
    if (matches(name, query))
      result.properties.emplace_back(name);
  for (auto const &name : m_options)
    if (matches(name, query))
      result.options.emplace_back(name);
  for (auto const &binding : m_bindings)
    if (matches(binding.key, query) || matches(binding.cmd, query) ||
        matches(binding.comment, query))
      result.bindings.emplace_back(binding);
  return result;
}
