#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Explicit, schema-checked authoring operations. No gameplay-specific behavior.
class FUnrealMCPAuthoringCommands
{
public:
    static TSharedPtr<FJsonObject> Execute(const TSharedPtr<FJsonObject>& Params);
};
