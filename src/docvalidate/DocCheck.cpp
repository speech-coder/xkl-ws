#include "DocCheck.h"

#include <yaml-cpp/yaml.h>

namespace DocCheck
{

Result check(const std::string &yamlOrJsonText)
{
    YAML::Node root;
    try
    {
        root = YAML::Load(yamlOrJsonText);
    }
    catch (const YAML::ParserException &e)
    {
        return {false, std::string("invalid YAML/JSON syntax: ") + e.what()};
    }
    catch (const YAML::Exception &e)
    {
        return {false, std::string("invalid document: ") + e.what()};
    }

    if (!root.IsDefined() || root.IsNull())
    {
        return {false, "document is empty"};
    }

    if (!root.IsMap())
    {
        return {false, "document must be a mapping/object at the top level"};
    }

    const YAML::Node schema = root["schema"];
    if (!schema || !schema.IsMap())
    {
        return {false, "missing required top-level 'schema' field (expected schema: {name, version})"};
    }

    if (!schema["name"] || schema["name"].IsNull())
    {
        return {false, "missing required 'schema.name' field"};
    }

    if (!schema["version"] || schema["version"].IsNull())
    {
        return {false, "missing required 'schema.version' field"};
    }

    return {true, ""};
}

}  // namespace DocCheck
