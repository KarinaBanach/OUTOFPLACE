#pragma once

#include "CoreMinimal.h"
#include "Json.h"
#include "Commands/UnrealMCPCommonUtils.h"

/**
 * Handler class for Project-wide MCP commands
 */
class UNREALMCP_API FUnrealMCPProjectCommands
{
public:
    FUnrealMCPProjectCommands();

    // Handle project commands
    TSharedPtr<FJsonObject> HandleCommand(const FString& CommandType, const TSharedPtr<FJsonObject>& Params);

    // See FUnrealMCPEditorCommands::GetCommandNames for why this exists.
    void GetCommandNames(TArray<FString>& OutNames) const { CommandMap.GetKeys(OutNames); }

private:
    TMap<FString, FMCPCommandHandler> CommandMap;

    // Specific project command handlers
    TSharedPtr<FJsonObject> HandleCreateInputMapping(const TSharedPtr<FJsonObject>& Params);
};