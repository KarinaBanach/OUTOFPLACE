#include "Commands/UnrealMCPCommonUtils.h"
#include "GameFramework/Actor.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "K2Node_Event.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallArrayFunction.h"
#include "K2Node_MakeArray.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "K2Node_InputAction.h"
#include "K2Node_Self.h"
#include "EdGraphSchema_K2.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Components/StaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "UObject/UObjectIterator.h"
#include "Engine/Selection.h"
#include "EditorAssetLibrary.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "BlueprintNodeSpawner.h"
#include "BlueprintActionDatabase.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// JSON Utilities
TSharedPtr<FJsonObject> FUnrealMCPCommonUtils::CreateErrorResponse(const FString& Message)
{
    TSharedPtr<FJsonObject> ResponseObject = MakeShared<FJsonObject>();
    ResponseObject->SetBoolField(TEXT("success"), false);
    ResponseObject->SetStringField(TEXT("error"), Message);
    return ResponseObject;
}

TSharedPtr<FJsonObject> FUnrealMCPCommonUtils::CreateSuccessResponse(const TSharedPtr<FJsonObject>& Data)
{
    TSharedPtr<FJsonObject> ResponseObject = MakeShared<FJsonObject>();
    ResponseObject->SetBoolField(TEXT("success"), true);
    
    if (Data.IsValid())
    {
        ResponseObject->SetObjectField(TEXT("data"), Data);
    }
    
    return ResponseObject;
}

void FUnrealMCPCommonUtils::GetIntArrayFromJson(const TSharedPtr<FJsonObject>& JsonObject, const FString& FieldName, TArray<int32>& OutArray)
{
    OutArray.Reset();
    
    if (!JsonObject->HasField(FieldName))
    {
        return;
    }
    
    const TArray<TSharedPtr<FJsonValue>>* JsonArray;
    if (JsonObject->TryGetArrayField(FieldName, JsonArray))
    {
        for (const TSharedPtr<FJsonValue>& Value : *JsonArray)
        {
            OutArray.Add((int32)Value->AsNumber());
        }
    }
}

void FUnrealMCPCommonUtils::GetFloatArrayFromJson(const TSharedPtr<FJsonObject>& JsonObject, const FString& FieldName, TArray<float>& OutArray)
{
    OutArray.Reset();
    
    if (!JsonObject->HasField(FieldName))
    {
        return;
    }
    
    const TArray<TSharedPtr<FJsonValue>>* JsonArray;
    if (JsonObject->TryGetArrayField(FieldName, JsonArray))
    {
        for (const TSharedPtr<FJsonValue>& Value : *JsonArray)
        {
            OutArray.Add((float)Value->AsNumber());
        }
    }
}

FVector2D FUnrealMCPCommonUtils::GetVector2DFromJson(const TSharedPtr<FJsonObject>& JsonObject, const FString& FieldName)
{
    FVector2D Result(0.0f, 0.0f);
    
    if (!JsonObject->HasField(FieldName))
    {
        return Result;
    }
    
    const TArray<TSharedPtr<FJsonValue>>* JsonArray;
    if (JsonObject->TryGetArrayField(FieldName, JsonArray) && JsonArray->Num() >= 2)
    {
        Result.X = (float)(*JsonArray)[0]->AsNumber();
        Result.Y = (float)(*JsonArray)[1]->AsNumber();
    }
    
    return Result;
}

FVector FUnrealMCPCommonUtils::GetVectorFromJson(const TSharedPtr<FJsonObject>& JsonObject, const FString& FieldName)
{
    FVector Result(0.0f, 0.0f, 0.0f);
    
    if (!JsonObject->HasField(FieldName))
    {
        return Result;
    }
    
    const TArray<TSharedPtr<FJsonValue>>* JsonArray;
    if (JsonObject->TryGetArrayField(FieldName, JsonArray) && JsonArray->Num() >= 3)
    {
        Result.X = (float)(*JsonArray)[0]->AsNumber();
        Result.Y = (float)(*JsonArray)[1]->AsNumber();
        Result.Z = (float)(*JsonArray)[2]->AsNumber();
    }
    
    return Result;
}

FRotator FUnrealMCPCommonUtils::GetRotatorFromJson(const TSharedPtr<FJsonObject>& JsonObject, const FString& FieldName)
{
    FRotator Result(0.0f, 0.0f, 0.0f);
    
    if (!JsonObject->HasField(FieldName))
    {
        return Result;
    }
    
    const TArray<TSharedPtr<FJsonValue>>* JsonArray;
    if (JsonObject->TryGetArrayField(FieldName, JsonArray) && JsonArray->Num() >= 3)
    {
        Result.Pitch = (float)(*JsonArray)[0]->AsNumber();
        Result.Yaw = (float)(*JsonArray)[1]->AsNumber();
        Result.Roll = (float)(*JsonArray)[2]->AsNumber();
    }
    
    return Result;
}

// Blueprint Utilities
UBlueprint* FUnrealMCPCommonUtils::FindBlueprint(const FString& BlueprintName)
{
    return FindBlueprintByName(BlueprintName);
}

UBlueprint* FUnrealMCPCommonUtils::FindBlueprintByName(const FString& BlueprintName)
{
    // If a full content path was passed (e.g. "/Game/INVENTORY/Core/Inventory_Player"),
    // use it directly instead of prefixing with /Game/Blueprints/.
    if (BlueprintName.StartsWith(TEXT("/")))
    {
        if (UBlueprint* Found = LoadObject<UBlueprint>(nullptr, *BlueprintName))
        {
            return Found;
        }
        // Fall through to asset-registry lookup by leaf name below.
    }
    else
    {
        FString AssetPath = TEXT("/Game/Blueprints/") + BlueprintName;
        if (UBlueprint* Found = LoadObject<UBlueprint>(nullptr, *AssetPath))
        {
            return Found;
        }
    }

    // Fallback: search the whole project's asset registry for a Blueprint asset
    // whose name matches, regardless of folder.
    FString LeafName = BlueprintName;
    int32 LastSlash;
    if (LeafName.FindLastChar(TEXT('/'), LastSlash))
    {
        LeafName = LeafName.Mid(LastSlash + 1);
    }

    FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
    TArray<FAssetData> AssetDataList;
    AssetRegistryModule.Get().GetAssetsByClass(FTopLevelAssetPath(TEXT("/Script/Engine"), TEXT("Blueprint")), AssetDataList, true);

    for (const FAssetData& AssetData : AssetDataList)
    {
        if (AssetData.AssetName.ToString().Equals(LeafName, ESearchCase::IgnoreCase))
        {
            return Cast<UBlueprint>(AssetData.GetAsset());
        }
    }

    // GetAssetsByClass(..., bSearchSubClasses=true) above should already cover
    // subclasses like WidgetBlueprint/AnimBlueprint, but as a last resort do a
    // brute-force scan of everything under /Game and Cast<UBlueprint> - this
    // catches any Blueprint-derived asset regardless of class, matching the
    // resolution used by get/set_data_asset_properties.
    TArray<FAssetData> AllAssets;
    AssetRegistryModule.Get().GetAssetsByPath(FName(TEXT("/Game")), AllAssets, true);
    for (const FAssetData& AssetData : AllAssets)
    {
        if (AssetData.AssetName.ToString().Equals(LeafName, ESearchCase::IgnoreCase))
        {
            if (UBlueprint* AsBlueprint = Cast<UBlueprint>(AssetData.GetAsset()))
            {
                return AsBlueprint;
            }
        }
    }

    return nullptr;
}

UEdGraph* FUnrealMCPCommonUtils::FindOrCreateEventGraph(UBlueprint* Blueprint)
{
    if (!Blueprint)
    {
        return nullptr;
    }
    
    // Try to find the event graph
    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        if (Graph->GetName().Contains(TEXT("EventGraph")))
        {
            return Graph;
        }
    }
    
    // Create a new event graph if none exists
    UEdGraph* NewGraph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, FName(TEXT("EventGraph")), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddUbergraphPage(Blueprint, NewGraph);
    return NewGraph;
}

// Blueprint node utilities
UK2Node_Event* FUnrealMCPCommonUtils::CreateEventNode(UEdGraph* Graph, const FString& EventName, const FVector2D& Position)
{
    if (!Graph)
    {
        return nullptr;
    }
    
    UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Graph);
    if (!Blueprint)
    {
        return nullptr;
    }
    
    // Check for existing event node with this exact name
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        UK2Node_Event* EventNode = Cast<UK2Node_Event>(Node);
        if (EventNode && EventNode->EventReference.GetMemberName() == FName(*EventName))
        {
            if (!EventNode->NodeGuid.IsValid())
            {
                EventNode->CreateNewGuid();
            }
            // Repair nodes created before the override-function fix: if this node isn't
            // properly flagged/targeted as a real function override, it compiles but is
            // never actually hooked up and silently never executes.
            if (!EventNode->bOverrideFunction || EventNode->EventReference.GetMemberParentClass() == Blueprint->GeneratedClass)
            {
                UFunction* EventFunction = Blueprint->GeneratedClass->FindFunctionByName(FName(*EventName));
                UClass* DeclaringClass = EventFunction ? EventFunction->GetOwnerClass() : nullptr;
                if (DeclaringClass)
                {
                    EventNode->EventReference.SetExternalMember(FName(*EventName), DeclaringClass);
                    EventNode->bOverrideFunction = true;
                    EventNode->ReconstructNode();
                    UE_LOG(LogTemp, Display, TEXT("Repaired malformed event node override for %s"), *EventName);
                }
            }
            UE_LOG(LogTemp, Display, TEXT("Using existing event node with name %s (ID: %s)"),
                *EventName, *EventNode->NodeGuid.ToString());
            return EventNode;
        }
    }

    // No existing node found, create a new one
    UK2Node_Event* EventNode = nullptr;
    
    // Find the function to create the event
    UClass* BlueprintClass = Blueprint->GeneratedClass;
    UFunction* EventFunction = BlueprintClass->FindFunctionByName(FName(*EventName));
    
    if (EventFunction)
    {
        // For a proper function override (BeginPlay, Tick, etc.), the EventReference must
        // point at the class that actually DECLARES the function (e.g. AActor/ACharacter),
        // not the Blueprint's own generated class, and bOverrideFunction must be set.
        // Otherwise the node compiles but is never hooked up as a real override and silently
        // never executes.
        UClass* DeclaringClass = EventFunction->GetOwnerClass();
        EventNode = NewObject<UK2Node_Event>(Graph);
        EventNode->EventReference.SetExternalMember(FName(*EventName), DeclaringClass ? DeclaringClass : BlueprintClass);
        EventNode->bOverrideFunction = true;
        EventNode->NodePosX = Position.X;
        EventNode->NodePosY = Position.Y;
        Graph->AddNode(EventNode, true);
        EventNode->CreateNewGuid();
        EventNode->PostPlacedNewNode();
        EventNode->AllocateDefaultPins();
        UE_LOG(LogTemp, Display, TEXT("Created new event node with name %s (ID: %s)"), 
            *EventName, *EventNode->NodeGuid.ToString());
    }
    else
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to find function for event name: %s"), *EventName);
    }
    
    return EventNode;
}

UK2Node_CallFunction* FUnrealMCPCommonUtils::CreateFunctionCallNode(UEdGraph* Graph, UFunction* Function, const FVector2D& Position)
{
    if (!Graph || !Function)
    {
        return nullptr;
    }
    
    // Array library functions (Array_Length, Array_Add, ...) are declared with
    // "ArrayParm" metadata and wildcard pins; they need the dedicated
    // UK2Node_CallArrayFunction subclass, which propagates the concrete array
    // type onto the wildcard pins when a connection is made. A plain
    // UK2Node_CallFunction would leave the pins wildcard forever and fail to
    // compile.
    UK2Node_CallFunction* FunctionNode = nullptr;
    if (Function->HasMetaData(TEXT("ArrayParm")))
    {
        FunctionNode = NewObject<UK2Node_CallArrayFunction>(Graph);
    }
    else
    {
        FunctionNode = NewObject<UK2Node_CallFunction>(Graph);
    }
    FunctionNode->SetFromFunction(Function);
    FunctionNode->NodePosX = Position.X;
    FunctionNode->NodePosY = Position.Y;
    Graph->AddNode(FunctionNode, true);
    FunctionNode->CreateNewGuid();
    FunctionNode->PostPlacedNewNode();
    FunctionNode->AllocateDefaultPins();
    
    return FunctionNode;
}

UK2Node_VariableGet* FUnrealMCPCommonUtils::CreateVariableGetNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& VariableName, const FVector2D& Position)
{
    if (!Graph || !Blueprint)
    {
        return nullptr;
    }
    
    UK2Node_VariableGet* VariableGetNode = NewObject<UK2Node_VariableGet>(Graph);
    
    FName VarName(*VariableName);
    FProperty* Property = FindFProperty<FProperty>(Blueprint->GeneratedClass, VarName);
    
    if (Property)
    {
        VariableGetNode->VariableReference.SetFromField<FProperty>(Property, false);
        VariableGetNode->NodePosX = Position.X;
        VariableGetNode->NodePosY = Position.Y;
        Graph->AddNode(VariableGetNode, true);
        VariableGetNode->PostPlacedNewNode();
        VariableGetNode->AllocateDefaultPins();
        
        return VariableGetNode;
    }
    
    return nullptr;
}

UK2Node_VariableSet* FUnrealMCPCommonUtils::CreateVariableSetNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& VariableName, const FVector2D& Position)
{
    if (!Graph || !Blueprint)
    {
        return nullptr;
    }
    
    UK2Node_VariableSet* VariableSetNode = NewObject<UK2Node_VariableSet>(Graph);
    
    FName VarName(*VariableName);
    FProperty* Property = FindFProperty<FProperty>(Blueprint->GeneratedClass, VarName);
    
    if (Property)
    {
        VariableSetNode->VariableReference.SetFromField<FProperty>(Property, false);
        VariableSetNode->NodePosX = Position.X;
        VariableSetNode->NodePosY = Position.Y;
        Graph->AddNode(VariableSetNode, true);
        VariableSetNode->PostPlacedNewNode();
        VariableSetNode->AllocateDefaultPins();
        
        return VariableSetNode;
    }
    
    return nullptr;
}

UK2Node_InputAction* FUnrealMCPCommonUtils::CreateInputActionNode(UEdGraph* Graph, const FString& ActionName, const FVector2D& Position)
{
    if (!Graph)
    {
        return nullptr;
    }
    
    UK2Node_InputAction* InputActionNode = NewObject<UK2Node_InputAction>(Graph);
    InputActionNode->InputActionName = FName(*ActionName);
    InputActionNode->NodePosX = Position.X;
    InputActionNode->NodePosY = Position.Y;
    Graph->AddNode(InputActionNode, true);
    InputActionNode->CreateNewGuid();
    InputActionNode->PostPlacedNewNode();
    InputActionNode->AllocateDefaultPins();
    
    return InputActionNode;
}

UK2Node_Self* FUnrealMCPCommonUtils::CreateSelfReferenceNode(UEdGraph* Graph, const FVector2D& Position)
{
    if (!Graph)
    {
        return nullptr;
    }
    
    UK2Node_Self* SelfNode = NewObject<UK2Node_Self>(Graph);
    SelfNode->NodePosX = Position.X;
    SelfNode->NodePosY = Position.Y;
    Graph->AddNode(SelfNode, true);
    SelfNode->CreateNewGuid();
    SelfNode->PostPlacedNewNode();
    SelfNode->AllocateDefaultPins();
    
    return SelfNode;
}

bool FUnrealMCPCommonUtils::ConnectGraphNodes(UEdGraph* Graph, UEdGraphNode* SourceNode, const FString& SourcePinName, 
                                           UEdGraphNode* TargetNode, const FString& TargetPinName)
{
    if (!Graph || !SourceNode || !TargetNode)
    {
        return false;
    }
    
    UEdGraphPin* SourcePin = FindPin(SourceNode, SourcePinName, EGPD_Output);
    UEdGraphPin* TargetPin = FindPin(TargetNode, TargetPinName, EGPD_Input);

    // MakeArray nodes grow on demand in the editor via right-click > Add pin.
    // Mirror that here: if the requested input pin (e.g. "[2]") doesn't exist
    // yet on a MakeArray node, add pins until it does, so callers can extend a
    // hardcoded array literal (like AGIS's Initialize Widgets widget list)
    // instead of being stuck at its authored size.
    if (!TargetPin && SourcePin)
    {
        if (UK2Node_MakeArray* MakeArrayNode = Cast<UK2Node_MakeArray>(TargetNode))
        {
            const int32 MaxNewPins = 16;
            for (int32 Attempt = 0; Attempt < MaxNewPins && !TargetPin; ++Attempt)
            {
                MakeArrayNode->AddInputPin();
                TargetPin = FindPin(TargetNode, TargetPinName, EGPD_Input);
            }
        }
    }

    if (SourcePin && TargetPin)
    {
        // Exec output pins can only ever drive one outgoing link (unlike data pins or
        // exec input pins, which can fan in from many sources). Re-linking one without
        // breaking the old link leaves the graph in an invalid state that only surfaces
        // as a compile error later, so replicate the schema's usual auto-replace behavior.
        if (SourcePin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
        {
            SourcePin->BreakAllPinLinks();
        }
        // Wildcard pins (e.g. on array library nodes) only take on a concrete
        // type through the schema's connection path, which notifies the node so
        // it can propagate the type. A raw MakeLinkTo would leave the pin
        // wildcard and the graph uncompilable, so route those through the schema.
        if (SourcePin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard ||
            TargetPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
        {
            const UEdGraphSchema* Schema = Graph->GetSchema();
            return Schema && Schema->TryCreateConnection(SourcePin, TargetPin);
        }
        SourcePin->MakeLinkTo(TargetPin);
        return true;
    }
    
    return false;
}

UEdGraphPin* FUnrealMCPCommonUtils::FindPin(UEdGraphNode* Node, const FString& PinName, EEdGraphPinDirection Direction)
{
    if (!Node)
    {
        return nullptr;
    }
    
    // Log all pins for debugging
    UE_LOG(LogTemp, Display, TEXT("FindPin: Looking for pin '%s' (Direction: %d) in node '%s'"), 
           *PinName, (int32)Direction, *Node->GetName());
    
    for (UEdGraphPin* Pin : Node->Pins)
    {
        UE_LOG(LogTemp, Display, TEXT("  - Available pin: '%s', Direction: %d, Category: %s"), 
               *Pin->PinName.ToString(), (int32)Pin->Direction, *Pin->PinType.PinCategory.ToString());
    }
    
    // First try exact match
    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin->PinName.ToString() == PinName && (Direction == EGPD_MAX || Pin->Direction == Direction))
        {
            UE_LOG(LogTemp, Display, TEXT("  - Found exact matching pin: '%s'"), *Pin->PinName.ToString());
            return Pin;
        }
    }
    
    // If no exact match and we're looking for a component reference, try case-insensitive match
    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin->PinName.ToString().Equals(PinName, ESearchCase::IgnoreCase) && 
            (Direction == EGPD_MAX || Pin->Direction == Direction))
        {
            UE_LOG(LogTemp, Display, TEXT("  - Found case-insensitive matching pin: '%s'"), *Pin->PinName.ToString());
            return Pin;
        }
    }
    
    // If we're looking for a component output and didn't find it by name, try to find the first data output pin
    if (Direction == EGPD_Output && Cast<UK2Node_VariableGet>(Node) != nullptr)
    {
        for (UEdGraphPin* Pin : Node->Pins)
        {
            if (Pin->Direction == EGPD_Output && Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec)
            {
                UE_LOG(LogTemp, Display, TEXT("  - Found fallback data output pin: '%s'"), *Pin->PinName.ToString());
                return Pin;
            }
        }
    }
    
    UE_LOG(LogTemp, Warning, TEXT("  - No matching pin found for '%s'"), *PinName);
    return nullptr;
}

// Actor utilities
TSharedPtr<FJsonValue> FUnrealMCPCommonUtils::ActorToJson(AActor* Actor)
{
    if (!Actor)
    {
        return MakeShared<FJsonValueNull>();
    }
    
    TSharedPtr<FJsonObject> ActorObject = MakeShared<FJsonObject>();
    ActorObject->SetStringField(TEXT("name"), Actor->GetName());
    ActorObject->SetStringField(TEXT("class"), Actor->GetClass()->GetName());
    
    FVector Location = Actor->GetActorLocation();
    TArray<TSharedPtr<FJsonValue>> LocationArray;
    LocationArray.Add(MakeShared<FJsonValueNumber>(Location.X));
    LocationArray.Add(MakeShared<FJsonValueNumber>(Location.Y));
    LocationArray.Add(MakeShared<FJsonValueNumber>(Location.Z));
    ActorObject->SetArrayField(TEXT("location"), LocationArray);
    
    FRotator Rotation = Actor->GetActorRotation();
    TArray<TSharedPtr<FJsonValue>> RotationArray;
    RotationArray.Add(MakeShared<FJsonValueNumber>(Rotation.Pitch));
    RotationArray.Add(MakeShared<FJsonValueNumber>(Rotation.Yaw));
    RotationArray.Add(MakeShared<FJsonValueNumber>(Rotation.Roll));
    ActorObject->SetArrayField(TEXT("rotation"), RotationArray);
    
    FVector Scale = Actor->GetActorScale3D();
    TArray<TSharedPtr<FJsonValue>> ScaleArray;
    ScaleArray.Add(MakeShared<FJsonValueNumber>(Scale.X));
    ScaleArray.Add(MakeShared<FJsonValueNumber>(Scale.Y));
    ScaleArray.Add(MakeShared<FJsonValueNumber>(Scale.Z));
    ActorObject->SetArrayField(TEXT("scale"), ScaleArray);
    
    return MakeShared<FJsonValueObject>(ActorObject);
}

TSharedPtr<FJsonObject> FUnrealMCPCommonUtils::ActorToJsonObject(AActor* Actor, bool bDetailed)
{
    if (!Actor)
    {
        return nullptr;
    }
    
    TSharedPtr<FJsonObject> ActorObject = MakeShared<FJsonObject>();
    ActorObject->SetStringField(TEXT("name"), Actor->GetName());
    ActorObject->SetStringField(TEXT("class"), Actor->GetClass()->GetName());
    
    FVector Location = Actor->GetActorLocation();
    TArray<TSharedPtr<FJsonValue>> LocationArray;
    LocationArray.Add(MakeShared<FJsonValueNumber>(Location.X));
    LocationArray.Add(MakeShared<FJsonValueNumber>(Location.Y));
    LocationArray.Add(MakeShared<FJsonValueNumber>(Location.Z));
    ActorObject->SetArrayField(TEXT("location"), LocationArray);
    
    FRotator Rotation = Actor->GetActorRotation();
    TArray<TSharedPtr<FJsonValue>> RotationArray;
    RotationArray.Add(MakeShared<FJsonValueNumber>(Rotation.Pitch));
    RotationArray.Add(MakeShared<FJsonValueNumber>(Rotation.Yaw));
    RotationArray.Add(MakeShared<FJsonValueNumber>(Rotation.Roll));
    ActorObject->SetArrayField(TEXT("rotation"), RotationArray);
    
    FVector Scale = Actor->GetActorScale3D();
    TArray<TSharedPtr<FJsonValue>> ScaleArray;
    ScaleArray.Add(MakeShared<FJsonValueNumber>(Scale.X));
    ScaleArray.Add(MakeShared<FJsonValueNumber>(Scale.Y));
    ScaleArray.Add(MakeShared<FJsonValueNumber>(Scale.Z));
    ActorObject->SetArrayField(TEXT("scale"), ScaleArray);
    
    return ActorObject;
}

UK2Node_Event* FUnrealMCPCommonUtils::FindExistingEventNode(UEdGraph* Graph, const FString& EventName)
{
    if (!Graph)
    {
        return nullptr;
    }

    // Look for existing event nodes
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        UK2Node_Event* EventNode = Cast<UK2Node_Event>(Node);
        if (EventNode && EventNode->EventReference.GetMemberName() == FName(*EventName))
        {
            UE_LOG(LogTemp, Display, TEXT("Found existing event node with name: %s"), *EventName);
            return EventNode;
        }
    }

    return nullptr;
}

namespace
{
    // One setter per property category, each returning true on success and
    // leaving OutErrorMessage set on failure. Split out of what used to be a
    // single ~250-line SetObjectProperty so each type's quirks (enum name
    // resolution, soft object paths, ...) can be read/changed in isolation.

    bool SetBoolPropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        ((FBoolProperty*)Property)->SetPropertyValue(PropertyAddr, Value->AsBool());
        return true;
    }

    bool SetIntPropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        FIntProperty* IntProperty = CastField<FIntProperty>(Property);
        if (!IntProperty)
        {
            OutErrorMessage = FString::Printf(TEXT("Property %s is not an int property"), *PropertyName);
            return false;
        }
        IntProperty->SetPropertyValue(PropertyAddr, static_cast<int32>(Value->AsNumber()));
        return true;
    }

    bool SetFloatPropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        ((FFloatProperty*)Property)->SetPropertyValue(PropertyAddr, Value->AsNumber());
        return true;
    }

    bool SetStringPropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        ((FStrProperty*)Property)->SetPropertyValue(PropertyAddr, Value->AsString());
        return true;
    }

    // Resolves an enum value from either a numeric JSON value, a numeric
    // string, a bare enum member name, or a qualified one (e.g.
    // "EAutoReceiveInput::Player0"). Shared by the byte-enum and true-enum
    // property setters below, which only differ in how they store the result.
    bool ResolveEnumValueFromJson(UEnum* EnumDef, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, int64& OutValue, FString& OutErrorMessage)
    {
        if (Value->Type == EJson::Number)
        {
            OutValue = static_cast<int64>(Value->AsNumber());
            return true;
        }

        FString EnumValueName = Value->AsString();
        if (EnumValueName.IsNumeric())
        {
            OutValue = FCString::Atoi64(*EnumValueName);
            return true;
        }

        if (EnumValueName.Contains(TEXT("::")))
        {
            EnumValueName.Split(TEXT("::"), nullptr, &EnumValueName);
        }

        int64 EnumValue = EnumDef->GetValueByNameString(EnumValueName);
        if (EnumValue == INDEX_NONE)
        {
            EnumValue = EnumDef->GetValueByNameString(Value->AsString());
        }

        if (EnumValue == INDEX_NONE)
        {
            UE_LOG(LogTemp, Warning, TEXT("Could not find enum value for '%s'. Available options:"), *EnumValueName);
            for (int32 i = 0; i < EnumDef->NumEnums(); i++)
            {
                UE_LOG(LogTemp, Warning, TEXT("  - %s (value: %d)"), *EnumDef->GetNameStringByIndex(i), EnumDef->GetValueByIndex(i));
            }
            OutErrorMessage = FString::Printf(TEXT("Could not find enum value for '%s'"), *EnumValueName);
            return false;
        }

        OutValue = EnumValue;
        return true;
    }

    bool SetBytePropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        FByteProperty* ByteProp = CastField<FByteProperty>(Property);
        UEnum* EnumDef = ByteProp ? ByteProp->GetIntPropertyEnum() : nullptr;

        if (!EnumDef)
        {
            // Regular (non-enum) byte property.
            ByteProp->SetPropertyValue(PropertyAddr, static_cast<uint8>(Value->AsNumber()));
            return true;
        }

        int64 EnumValue = 0;
        if (!ResolveEnumValueFromJson(EnumDef, Value, PropertyName, EnumValue, OutErrorMessage))
        {
            return false;
        }
        ByteProp->SetPropertyValue(PropertyAddr, static_cast<uint8>(EnumValue));
        UE_LOG(LogTemp, Display, TEXT("Setting enum property %s to value: %lld"), *PropertyName, EnumValue);
        return true;
    }

    bool SetEnumPropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        FEnumProperty* EnumProp = CastField<FEnumProperty>(Property);
        UEnum* EnumDef = EnumProp ? EnumProp->GetEnum() : nullptr;
        FNumericProperty* UnderlyingNumericProp = EnumProp ? EnumProp->GetUnderlyingProperty() : nullptr;

        if (!EnumDef || !UnderlyingNumericProp)
        {
            OutErrorMessage = FString::Printf(TEXT("Malformed enum property: %s"), *PropertyName);
            return false;
        }

        int64 EnumValue = 0;
        if (!ResolveEnumValueFromJson(EnumDef, Value, PropertyName, EnumValue, OutErrorMessage))
        {
            return false;
        }
        UnderlyingNumericProp->SetIntPropertyValue(PropertyAddr, EnumValue);
        UE_LOG(LogTemp, Display, TEXT("Setting enum property %s to value: %lld"), *PropertyName, EnumValue);
        return true;
    }

    bool SetObjectRefPropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        FObjectProperty* ObjProp = CastField<FObjectProperty>(Property);
        FString ObjectPath = Value->AsString();

        UObject* Loaded = StaticLoadObject(ObjProp->PropertyClass, nullptr, *ObjectPath);
        if (!Loaded && !ObjectPath.Contains(TEXT(".")))
        {
            // Allow a bare content path like "/Game/Foo/Bar" without the
            // trailing ".Bar" object name that StaticLoadObject expects.
            FString LeafName;
            int32 LastSlash;
            if (ObjectPath.FindLastChar(TEXT('/'), LastSlash))
            {
                LeafName = ObjectPath.Mid(LastSlash + 1);
            }
            if (!LeafName.IsEmpty())
            {
                Loaded = StaticLoadObject(ObjProp->PropertyClass, nullptr, *(ObjectPath + TEXT(".") + LeafName));
            }
        }

        if (!Loaded)
        {
            OutErrorMessage = FString::Printf(TEXT("Could not load object '%s' (expected class %s) for property %s"),
                                            *ObjectPath, *ObjProp->PropertyClass->GetName(), *PropertyName);
            return false;
        }

        ObjProp->SetObjectPropertyValue(PropertyAddr, Loaded);
        return true;
    }

    bool SetSoftObjectPropertyFromJson(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        FSoftObjectProperty* SoftObjProp = CastField<FSoftObjectProperty>(Property);
        FSoftObjectPtr NewPtr(FSoftObjectPath(Value->AsString()));
        SoftObjProp->SetPropertyValue(PropertyAddr, NewPtr);
        return true;
    }

    // Generic fallback for everything else (structs, arrays, maps...): treat
    // the JSON string as engine ImportText format - the same convention as
    // set_data_asset_properties. Partial struct text (e.g. only ItemID) only
    // touches the listed members.
    bool SetPropertyViaImportTextFallback(FProperty* Property, void* PropertyAddr, const TSharedPtr<FJsonValue>& Value, const FString& PropertyName, FString& OutErrorMessage)
    {
        if (Value->Type != EJson::String)
        {
            OutErrorMessage = FString::Printf(TEXT("Unsupported property type: %s for property %s"),
                                            *Property->GetClass()->GetName(), *PropertyName);
            return false;
        }

        const TCHAR* ImportResult = Property->ImportText_Direct(*Value->AsString(), PropertyAddr, nullptr, PPF_None);
        if (!ImportResult)
        {
            OutErrorMessage = FString::Printf(TEXT("ImportText failed for property %s (value: %s)"), *PropertyName, *Value->AsString());
            return false;
        }
        return true;
    }
}

bool FUnrealMCPCommonUtils::SetObjectProperty(UObject* Object, const FString& PropertyName,
                                     const TSharedPtr<FJsonValue>& Value, FString& OutErrorMessage)
{
    if (!Object)
    {
        OutErrorMessage = TEXT("Invalid object");
        return false;
    }

    FProperty* Property = Object->GetClass()->FindPropertyByName(*PropertyName);
    if (!Property)
    {
        OutErrorMessage = FString::Printf(TEXT("Property not found: %s"), *PropertyName);
        return false;
    }

    void* PropertyAddr = Property->ContainerPtrToValuePtr<void>(Object);

    if (Property->IsA<FBoolProperty>())        return SetBoolPropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
    if (Property->IsA<FIntProperty>())         return SetIntPropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
    if (Property->IsA<FFloatProperty>())       return SetFloatPropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
    if (Property->IsA<FStrProperty>())         return SetStringPropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
    if (Property->IsA<FByteProperty>())        return SetBytePropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
    if (Property->IsA<FEnumProperty>())        return SetEnumPropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
    if (Property->IsA<FObjectProperty>())      return SetObjectRefPropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
    if (Property->IsA<FSoftObjectProperty>())  return SetSoftObjectPropertyFromJson(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);

    return SetPropertyViaImportTextFallback(Property, PropertyAddr, Value, PropertyName, OutErrorMessage);
}

TSharedPtr<FJsonObject> FUnrealMCPCommonUtils::NodeToJson(UEdGraphNode* Node, const FString& GraphName, bool bFullDetail)
{
    TSharedPtr<FJsonObject> NodeObj = MakeShared<FJsonObject>();
    if (!Node)
    {
        return NodeObj;
    }

    NodeObj->SetStringField(TEXT("guid"), Node->NodeGuid.ToString());
    NodeObj->SetStringField(TEXT("title"), Node->GetNodeTitle(ENodeTitleType::ListView).ToString());
    if (!GraphName.IsEmpty())
    {
        NodeObj->SetStringField(TEXT("graph"), GraphName);
    }

    if (!bFullDetail)
    {
        return NodeObj;
    }

    TArray<TSharedPtr<FJsonValue>> ExecPinArray;
    TArray<TSharedPtr<FJsonValue>> DataPinArray;
    for (UEdGraphPin* Pin : Node->Pins)
    {
        const bool bIsExec = Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec;

        TSharedPtr<FJsonObject> PinObj = MakeShared<FJsonObject>();
        PinObj->SetStringField(TEXT("pin_name"), Pin->PinName.ToString());
        PinObj->SetStringField(TEXT("direction"), Pin->Direction == EGPD_Input ? TEXT("input") : TEXT("output"));
        PinObj->SetBoolField(TEXT("linked"), Pin->LinkedTo.Num() > 0);
        if (!bIsExec)
        {
            PinObj->SetStringField(TEXT("type"), Pin->PinType.PinCategory.ToString());
            // For unlinked input data pins the literal default is what the
            // node will actually use at runtime (e.g. a Branch condition
            // stuck on false) - surface it.
            if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0)
            {
                PinObj->SetStringField(TEXT("default_value"), Pin->DefaultObject ? Pin->DefaultObject->GetPathName() : Pin->DefaultValue);
            }
        }

        TArray<TSharedPtr<FJsonValue>> LinkedToArray;
        for (UEdGraphPin* LinkedPin : Pin->LinkedTo)
        {
            TSharedPtr<FJsonObject> LinkObj = MakeShared<FJsonObject>();
            LinkObj->SetStringField(TEXT("node_guid"), LinkedPin->GetOwningNode()->NodeGuid.ToString());
            LinkObj->SetStringField(TEXT("node_title"), LinkedPin->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString());
            LinkObj->SetStringField(TEXT("pin_name"), LinkedPin->PinName.ToString());
            LinkedToArray.Add(MakeShared<FJsonValueObject>(LinkObj));
        }
        PinObj->SetArrayField(TEXT("linked_to"), LinkedToArray);

        (bIsExec ? ExecPinArray : DataPinArray).Add(MakeShared<FJsonValueObject>(PinObj));
    }
    NodeObj->SetArrayField(TEXT("exec_pins"), ExecPinArray);
    NodeObj->SetArrayField(TEXT("data_pins"), DataPinArray);

    return NodeObj;
}