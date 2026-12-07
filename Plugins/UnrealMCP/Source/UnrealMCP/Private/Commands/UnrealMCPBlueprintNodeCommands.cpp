#include "Commands/UnrealMCPBlueprintNodeCommands.h"
#include "Commands/UnrealMCPAuthoringCommands.h"
#include "Commands/UnrealMCPCommonUtils.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "K2Node_Event.h"
#include "K2Node_CallFunction.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "K2Node_InputAction.h"
#include "K2Node_Self.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "GameFramework/InputSettings.h"
#include "Camera/CameraActor.h"
#include "Kismet/GameplayStatics.h"
#include "EdGraphSchema_K2.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "K2Node_Composite.h"
#include "K2Node_MakeArray.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_ExecutionSequence.h"

namespace
{
    // Older/marketplace Blueprints often organize BeginPlay logic inside a
    // collapsed K2Node_Composite ("comment box" you can enter) - its nodes
    // live in a separate BoundGraph that isn't part of Blueprint->UbergraphPages/
    // FunctionGraphs/MacroGraphs directly. Recurse into any Composite found so
    // node search/connection also reaches nodes organized that way.
    void CollectGraphsRecursive(UEdGraph* Graph, TArray<UEdGraph*>& OutGraphs)
    {
        if (!Graph || OutGraphs.Contains(Graph))
        {
            return;
        }
        OutGraphs.Add(Graph);
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (UK2Node_Composite* Composite = Cast<UK2Node_Composite>(Node))
            {
                CollectGraphsRecursive(Composite->BoundGraph, OutGraphs);
            }
        }
    }

    TArray<UEdGraph*> CollectAllBlueprintGraphs(UBlueprint* Blueprint)
    {
        TArray<UEdGraph*> AllGraphs;
        if (!Blueprint)
        {
            return AllGraphs;
        }
        // Passive read only - FindOrCreateEventGraph must NOT be used here: on
        // Blueprints that legitimately have no ubergraph (Function/Macro
        // libraries), it would CREATE one and corrupt the asset ("UberGraphFrame
        // cannot be declared in FunctionLibrary" compile error). UbergraphPages
        // below already covers every existing event graph.
        for (UEdGraph* Graph : Blueprint->UbergraphPages)
        {
            CollectGraphsRecursive(Graph, AllGraphs);
        }
        for (UEdGraph* Graph : Blueprint->FunctionGraphs)
        {
            CollectGraphsRecursive(Graph, AllGraphs);
        }
        for (UEdGraph* Graph : Blueprint->MacroGraphs)
        {
            CollectGraphsRecursive(Graph, AllGraphs);
        }
        // Implemented-interface function graphs (e.g. a widget's "Get All
        // Container Widgets" from BPI_SlotWidgets) are stored per interface
        // description, NOT in FunctionGraphs - without this they are invisible
        // to every node search.
        for (const FBPInterfaceDescription& InterfaceDesc : Blueprint->ImplementedInterfaces)
        {
            for (UEdGraph* Graph : InterfaceDesc.Graphs)
            {
                CollectGraphsRecursive(Graph, AllGraphs);
            }
        }
        return AllGraphs;
    }
}

namespace
{
    // --- add_blueprint_function_node piggyback ops -------------------------
    // Each creates one K2 node type that isn't reachable through the normal
    // UFunction-lookup path below, and returns the same {node_id: ...} shape
    // as a real function-call node.

    TSharedPtr<FJsonObject> MakeNodeIdResponse(UEdGraphNode* Node)
    {
        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("node_id"), Node->NodeGuid.ToString());
        return ResultObj;
    }

    TSharedPtr<FJsonObject> HandleCastOp(UEdGraph* EventGraph, UBlueprint* Blueprint, const FString& ClassPath, const FVector2D& NodePosition)
    {
        UClass* TargetType = LoadObject<UClass>(nullptr, *ClassPath);
        if (!TargetType)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Cast target class not found: %s"), *ClassPath));
        }
        UK2Node_DynamicCast* CastNode = NewObject<UK2Node_DynamicCast>(EventGraph);
        CastNode->TargetType = TargetType;
        CastNode->NodePosX = NodePosition.X;
        CastNode->NodePosY = NodePosition.Y;
        EventGraph->AddNode(CastNode, true);
        CastNode->CreateNewGuid();
        CastNode->PostPlacedNewNode();
        CastNode->AllocateDefaultPins();
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
        return MakeNodeIdResponse(CastNode);
    }

    // Note: no dedicated ISVALID op - use the pure "IsValid" function
    // (target=KismetSystemLibrary) feeding a BRANCH node instead; the exec-style
    // "Is Valid" node seen in AGIS graphs is a StandardMacros macro instance,
    // not a standalone K2Node class, not worth wrapping for this.
    TSharedPtr<FJsonObject> HandleBranchOp(UEdGraph* EventGraph, UBlueprint* Blueprint, const FVector2D& NodePosition)
    {
        UK2Node_IfThenElse* BranchNode = NewObject<UK2Node_IfThenElse>(EventGraph);
        BranchNode->NodePosX = NodePosition.X;
        BranchNode->NodePosY = NodePosition.Y;
        EventGraph->AddNode(BranchNode, true);
        BranchNode->CreateNewGuid();
        BranchNode->PostPlacedNewNode();
        BranchNode->AllocateDefaultPins();
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
        return MakeNodeIdResponse(BranchNode);
    }

    TSharedPtr<FJsonObject> HandleSequenceOp(UEdGraph* EventGraph, UBlueprint* Blueprint, const FString& NumPinsStr, const FVector2D& NodePosition)
    {
        const int32 NumPins = FMath::Clamp(FCString::Atoi(*NumPinsStr), 2, 16);
        UK2Node_ExecutionSequence* SequenceNode = NewObject<UK2Node_ExecutionSequence>(EventGraph);
        SequenceNode->NodePosX = NodePosition.X;
        SequenceNode->NodePosY = NodePosition.Y;
        EventGraph->AddNode(SequenceNode, true);
        SequenceNode->CreateNewGuid();
        SequenceNode->PostPlacedNewNode();
        SequenceNode->AllocateDefaultPins();
        // Default pin count is 2 (then_0/then_1); add more as requested.
        for (int32 i = 2; i < NumPins; ++i)
        {
            SequenceNode->AddInputPin();
        }
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
        return MakeNodeIdResponse(SequenceNode);
    }

    TSharedPtr<FJsonObject> HandleGetVarOp(UEdGraph* EventGraph, UBlueprint* Blueprint, const FString& VarName, const FVector2D& NodePosition)
    {
        UK2Node_VariableGet* GetNode = NewObject<UK2Node_VariableGet>(EventGraph);
        GetNode->VariableReference.SetSelfMember(FName(*VarName));
        GetNode->NodePosX = NodePosition.X;
        GetNode->NodePosY = NodePosition.Y;
        EventGraph->AddNode(GetNode, true);
        GetNode->CreateNewGuid();
        GetNode->PostPlacedNewNode();
        GetNode->AllocateDefaultPins();
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
        return MakeNodeIdResponse(GetNode);
    }

    TSharedPtr<FJsonObject> HandleSetVarOp(UEdGraph* EventGraph, UBlueprint* Blueprint, const FString& VarName, const FVector2D& NodePosition)
    {
        UK2Node_VariableSet* SetNode = NewObject<UK2Node_VariableSet>(EventGraph);
        SetNode->VariableReference.SetSelfMember(FName(*VarName));
        SetNode->NodePosX = NodePosition.X;
        SetNode->NodePosY = NodePosition.Y;
        EventGraph->AddNode(SetNode, true);
        SetNode->CreateNewGuid();
        SetNode->PostPlacedNewNode();
        SetNode->AllocateDefaultPins();
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
        return MakeNodeIdResponse(SetNode);
    }

    // --- connect_blueprint_nodes piggyback ops ------------------------------
    // Each operates on TargetNode/TargetPinName (SourceNode/SourcePinName are
    // repurposed as the op selector + sometimes an inline value); OwningGraph
    // is the graph both nodes were found in.

    TSharedPtr<FJsonObject> HandleBreakPinOp(UBlueprint* Blueprint, UEdGraphNode* TargetNode, const FString& TargetNodeId, const FString& TargetPinName)
    {
        UEdGraphPin* PinToBreak = FUnrealMCPCommonUtils::FindPin(TargetNode, TargetPinName, EGPD_MAX);
        if (!PinToBreak)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Pin not found: %s"), *TargetPinName));
        }
        PinToBreak->BreakAllPinLinks();
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("target_node_id"), TargetNodeId);
        ResultObj->SetStringField(TEXT("broken_pin"), TargetPinName);
        return ResultObj;
    }

    TSharedPtr<FJsonObject> HandleSplitPinOp(UBlueprint* Blueprint, UEdGraph* OwningGraph, UEdGraphNode* TargetNode, const FString& TargetNodeId, const FString& TargetPinName)
    {
        UEdGraphPin* PinToSplit = FUnrealMCPCommonUtils::FindPin(TargetNode, TargetPinName, EGPD_MAX);
        if (!PinToSplit)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Pin not found: %s"), *TargetPinName));
        }
        const UEdGraphSchema_K2* K2Schema = Cast<UEdGraphSchema_K2>(OwningGraph->GetSchema());
        if (!K2Schema || !K2Schema->CanSplitStructPin(*PinToSplit))
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Pin cannot be split: %s"), *TargetPinName));
        }
        K2Schema->SplitPin(PinToSplit, true);
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

        // Report the resulting sub-pin names so the caller can wire them.
        TArray<TSharedPtr<FJsonValue>> SubPinArray;
        for (UEdGraphPin* Pin : TargetNode->Pins)
        {
            if (Pin->ParentPin == PinToSplit)
            {
                SubPinArray.Add(MakeShared<FJsonValueString>(Pin->PinName.ToString()));
            }
        }
        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("target_node_id"), TargetNodeId);
        ResultObj->SetStringField(TEXT("split_pin"), TargetPinName);
        ResultObj->SetArrayField(TEXT("sub_pins"), SubPinArray);
        return ResultObj;
    }

    TSharedPtr<FJsonObject> HandleSetDefaultOp(UBlueprint* Blueprint, UEdGraphNode* TargetNode, const FString& TargetNodeId, const FString& TargetPinName, const FString& Value)
    {
        UEdGraphPin* PinToSet = FUnrealMCPCommonUtils::FindPin(TargetNode, TargetPinName, EGPD_Input);
        if (!PinToSet)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Pin not found: %s"), *TargetPinName));
        }
        PinToSet->DefaultValue = Value;
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("target_node_id"), TargetNodeId);
        ResultObj->SetStringField(TEXT("set_pin"), TargetPinName);
        ResultObj->SetStringField(TEXT("value"), Value);
        return ResultObj;
    }

    TSharedPtr<FJsonObject> HandleDeleteNodeOp(UBlueprint* Blueprint, UEdGraphNode* TargetNode, const FString& TargetNodeId)
    {
        TargetNode->BreakAllNodeLinks();
        FBlueprintEditorUtils::RemoveNode(Blueprint, TargetNode, true);

        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("deleted_node_id"), TargetNodeId);
        return ResultObj;
    }

    TSharedPtr<FJsonObject> HandleRemovePinOp(UBlueprint* Blueprint, UEdGraphNode* TargetNode, const FString& TargetNodeId, const FString& TargetPinName)
    {
        UK2Node_MakeArray* MakeArrayNode = Cast<UK2Node_MakeArray>(TargetNode);
        if (!MakeArrayNode)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("REMOVE_PIN target node is not a MakeArray node"));
        }
        UEdGraphPin* PinToRemove = FUnrealMCPCommonUtils::FindPin(MakeArrayNode, TargetPinName, EGPD_Input);
        if (!PinToRemove)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Pin not found on MakeArray: %s"), *TargetPinName));
        }
        PinToRemove->BreakAllPinLinks();
        MakeArrayNode->RemoveInputPin(PinToRemove);
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("target_node_id"), TargetNodeId);
        ResultObj->SetStringField(TEXT("removed_pin"), TargetPinName);
        return ResultObj;
    }

    // --- normal function-call node creation ---------------------------------

    // Resolves `Target` (an SCS component instance name, a self-member object
    // variable name, a bare/prefixed/suffixed class name, or the special-cased
    // "UGameplayStatics") to a UClass to search for FunctionName on.
    // bOutIsComponent is set when Target names a self-context instance (component
    // or object variable) rather than a plain global class, which later steps
    // need to know so they can wire a "get <Target>" node into the call's self pin.
    UClass* ResolveTargetClassFromString(UBlueprint* Blueprint, const FString& Target, bool& bOutIsComponent)
    {
        bOutIsComponent = false;
        UClass* TargetClass = nullptr;

        // First, check if Target refers to a component instance owned by this Blueprint
        // (e.g. an SCS node added via add_component_to_blueprint), so functions can be
        // called on that component instance rather than treating Target as a class name.
        if (Blueprint->SimpleConstructionScript)
        {
            for (USCS_Node* ScsNode : Blueprint->SimpleConstructionScript->GetAllNodes())
            {
                if (ScsNode && ScsNode->GetVariableName().ToString().Equals(Target, ESearchCase::IgnoreCase))
                {
                    TargetClass = ScsNode->ComponentClass;
                    bOutIsComponent = true;
                    UE_LOG(LogTemp, Display, TEXT("Resolved target '%s' as component instance of class '%s'"),
                           *Target, TargetClass ? *TargetClass->GetName() : TEXT("Unknown"));
                    return TargetClass;
                }
            }
        }

        // Not a component - check if Target refers to a plain object-reference Blueprint
        // variable instead (e.g. a widget created earlier and stored in a UPROPERTY, like
        // "InventoryScreen"). The same self-context VariableGet wiring below works for any
        // self member by name, component or not, so reuse the bOutIsComponent flag.
        if (Blueprint->GeneratedClass)
        {
            if (FObjectProperty* ObjProp = CastField<FObjectProperty>(Blueprint->GeneratedClass->FindPropertyByName(*Target)))
            {
                TargetClass = ObjProp->PropertyClass;
                bOutIsComponent = true;
                UE_LOG(LogTemp, Display, TEXT("Resolved target '%s' as object variable of class '%s'"),
                       *Target, TargetClass ? *TargetClass->GetName() : TEXT("Unknown"));
                return TargetClass;
            }
        }

        // First try without a prefix
        TargetClass = FindFirstObject<UClass>(*Target);
        UE_LOG(LogTemp, Display, TEXT("Tried to find class '%s': %s"),
               *Target, TargetClass ? TEXT("Found") : TEXT("Not found"));

        // If not found, try with U prefix (common convention for UE classes)
        if (!TargetClass && !Target.StartsWith(TEXT("U")))
        {
            FString TargetWithPrefix = FString(TEXT("U")) + Target;
            TargetClass = FindFirstObject<UClass>(*TargetWithPrefix);
            UE_LOG(LogTemp, Display, TEXT("Tried to find class '%s': %s"),
                   *TargetWithPrefix, TargetClass ? TEXT("Found") : TEXT("Not found"));
        }

        // If still not found, try with common component names
        if (!TargetClass)
        {
            TArray<FString> PossibleClassNames;
            PossibleClassNames.Add(FString(TEXT("U")) + Target + TEXT("Component"));
            PossibleClassNames.Add(Target + TEXT("Component"));

            for (const FString& ClassName : PossibleClassNames)
            {
                TargetClass = FindFirstObject<UClass>(*ClassName);
                if (TargetClass)
                {
                    UE_LOG(LogTemp, Display, TEXT("Found class using alternative name '%s'"), *ClassName);
                    break;
                }
            }
        }

        // Special case handling for common classes like UGameplayStatics
        if (!TargetClass && Target == TEXT("UGameplayStatics"))
        {
            TargetClass = FindFirstObject<UClass>(TEXT("UGameplayStatics"));
            if (!TargetClass)
            {
                TargetClass = LoadObject<UClass>(nullptr, TEXT("/Script/Engine.GameplayStatics"));
                UE_LOG(LogTemp, Display, TEXT("Explicitly loading GameplayStatics: %s"),
                       TargetClass ? TEXT("Success") : TEXT("Failed"));
            }
        }

        return TargetClass;
    }

    // Searches TargetClass and its superclasses for FunctionName (exact, then
    // case-insensitive). Also covers one hardcoded special case
    // (GameplayStatics::GetActorOfClass) that needs the call node built
    // directly rather than going through CreateFunctionCallNode - if that path
    // is taken, OutFunctionNode is set and the returned UFunction* is null.
    UFunction* FindFunctionOnClass(UClass* TargetClass, const FString& FunctionName, UEdGraph* EventGraph, const FVector2D& NodePosition, UK2Node_CallFunction*& OutFunctionNode)
    {
        UE_LOG(LogTemp, Display, TEXT("Looking for function '%s' in class '%s'"),
               *FunctionName, *TargetClass->GetName());

        UClass* CurrentClass = TargetClass;
        UFunction* Function = nullptr;
        while (!Function && CurrentClass)
        {
            UE_LOG(LogTemp, Display, TEXT("Searching in class: %s"), *CurrentClass->GetName());
            Function = CurrentClass->FindFunctionByName(*FunctionName);
            if (!Function)
            {
                for (TFieldIterator<UFunction> FuncIt(CurrentClass); FuncIt; ++FuncIt)
                {
                    UFunction* AvailableFunc = *FuncIt;
                    if (AvailableFunc->GetName().Equals(FunctionName, ESearchCase::IgnoreCase))
                    {
                        UE_LOG(LogTemp, Display, TEXT("  - Found case-insensitive match: %s"), *AvailableFunc->GetName());
                        Function = AvailableFunc;
                        break;
                    }
                }
            }
            CurrentClass = CurrentClass->GetSuperClass();
        }

        if (!Function && TargetClass->GetName() == TEXT("GameplayStatics") &&
            FunctionName.Equals(TEXT("GetActorOfClass"), ESearchCase::IgnoreCase))
        {
            UE_LOG(LogTemp, Display, TEXT("Using special case handling for GameplayStatics::GetActorOfClass"));
            OutFunctionNode = NewObject<UK2Node_CallFunction>(EventGraph);
            if (OutFunctionNode)
            {
                OutFunctionNode->FunctionReference.SetExternalMember(FName(TEXT("GetActorOfClass")), TargetClass);
                OutFunctionNode->NodePosX = NodePosition.X;
                OutFunctionNode->NodePosY = NodePosition.Y;
                EventGraph->AddNode(OutFunctionNode);
                OutFunctionNode->CreateNewGuid();
                OutFunctionNode->PostPlacedNewNode();
                OutFunctionNode->AllocateDefaultPins();
                UE_LOG(LogTemp, Display, TEXT("Created GetActorOfClass node directly"));
            }
        }

        return Function;
    }

    // If the target was a component/object-variable instance (see
    // ResolveTargetClassFromString), wires a fresh self-context "get <Target>"
    // node into the function call's self pin so it calls on that instance.
    void WireComponentSelfPin(UEdGraph* EventGraph, UK2Node_CallFunction* FunctionNode, const FString& Target)
    {
        UEdGraphPin* SelfPin = FUnrealMCPCommonUtils::FindPin(FunctionNode, TEXT("self"), EGPD_Input);
        if (!SelfPin)
        {
            return;
        }

        UK2Node_VariableGet* GetComponentNode = NewObject<UK2Node_VariableGet>(EventGraph);
        if (!GetComponentNode)
        {
            return;
        }

        GetComponentNode->VariableReference.SetSelfMember(FName(*Target));
        GetComponentNode->NodePosX = FunctionNode->NodePosX - 200;
        GetComponentNode->NodePosY = FunctionNode->NodePosY;
        EventGraph->AddNode(GetComponentNode);
        GetComponentNode->CreateNewGuid();
        GetComponentNode->PostPlacedNewNode();
        GetComponentNode->AllocateDefaultPins();
        GetComponentNode->ReconstructNode();

        UEdGraphPin* ComponentOutputPin = FUnrealMCPCommonUtils::FindPin(GetComponentNode, Target, EGPD_Output);
        if (ComponentOutputPin)
        {
            SelfPin->MakeLinkTo(ComponentOutputPin);
        }
    }

    // Sets one already-located parameter pin's literal default value from a
    // JSON value, dispatching on the pin's K2 category. Class-reference pins
    // (PC_Class) are the one case that can fail outright (class not found /
    // TrySetDefaultObject rejected) - everything else best-efforts and logs.
    // Returns false with OutErrorMessage set only for that class-ref failure
    // case, matching the original behavior of aborting the whole params loop.
    bool ApplyOneFunctionCallParam(UEdGraph* EventGraph, UEdGraphPin* ParamPin, const FString& ParamName, const TSharedPtr<FJsonValue>& ParamValue, FString& OutErrorMessage)
    {
        if (ParamValue->Type == EJson::String)
        {
            const FString StringVal = ParamValue->AsString();

            if (ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Class)
            {
                // For class references, we require the exact class name with proper prefix
                // - Actor classes must start with 'A' (e.g., ACameraActor)
                // - Non-actor classes must start with 'U' (e.g., UObject)
                const FString& ClassName = StringVal;
                UClass* Class = FindFirstObject<UClass>(*ClassName);
                if (!Class)
                {
                    Class = LoadObject<UClass>(nullptr, *ClassName);
                }
                if (!Class)
                {
                    Class = LoadObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/Engine.%s"), *ClassName));
                }
                if (!Class)
                {
                    OutErrorMessage = FString::Printf(TEXT("Failed to find class '%s'"), *ClassName);
                    return false;
                }

                const UEdGraphSchema_K2* K2Schema = Cast<const UEdGraphSchema_K2>(EventGraph->GetSchema());
                if (!K2Schema)
                {
                    OutErrorMessage = TEXT("Failed to get K2Schema");
                    return false;
                }

                K2Schema->TrySetDefaultObject(*ParamPin, Class);
                if (ParamPin->DefaultObject != Class)
                {
                    OutErrorMessage = FString::Printf(TEXT("Failed to set class reference for pin '%s'"), *ParamPin->PinName.ToString());
                    return false;
                }
                return true;
            }
            if (ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Int)
            {
                ParamPin->DefaultValue = FString::FromInt(FMath::RoundToInt(ParamValue->AsNumber()));
            }
            else if (ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Float)
            {
                ParamPin->DefaultValue = FString::SanitizeFloat(ParamValue->AsNumber());
            }
            else if (ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean)
            {
                ParamPin->DefaultValue = ParamValue->AsBool() ? TEXT("true") : TEXT("false");
            }
            else if (ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_String ||
                     ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text ||
                     ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Name)
            {
                ParamPin->DefaultValue = StringVal;
            }
            else if (ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Struct && ParamPin->PinType.PinSubCategoryObject == TBaseStructure<FVector>::Get())
            {
                const TArray<TSharedPtr<FJsonValue>>* ArrayValue;
                if (ParamValue->TryGetArray(ArrayValue) && ArrayValue->Num() == 3)
                {
                    ParamPin->DefaultValue = FString::Printf(TEXT("(X=%f,Y=%f,Z=%f)"),
                        (*ArrayValue)[0]->AsNumber(), (*ArrayValue)[1]->AsNumber(), (*ArrayValue)[2]->AsNumber());
                }
            }
        }
        else if (ParamValue->Type == EJson::Number)
        {
            if (ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Int)
            {
                ParamPin->DefaultValue = FString::FromInt(FMath::RoundToInt(ParamValue->AsNumber()));
            }
            else
            {
                ParamPin->DefaultValue = FString::SanitizeFloat(ParamValue->AsNumber());
            }
        }
        else if (ParamValue->Type == EJson::Boolean)
        {
            ParamPin->DefaultValue = ParamValue->AsBool() ? TEXT("true") : TEXT("false");
        }
        else if (ParamValue->Type == EJson::Array)
        {
            const TArray<TSharedPtr<FJsonValue>>* ArrayValue;
            if (ParamValue->TryGetArray(ArrayValue) && ArrayValue->Num() == 3 &&
                ParamPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Struct &&
                ParamPin->PinType.PinSubCategoryObject == TBaseStructure<FVector>::Get())
            {
                ParamPin->DefaultValue = FString::Printf(TEXT("(X=%f,Y=%f,Z=%f)"),
                    (*ArrayValue)[0]->AsNumber(), (*ArrayValue)[1]->AsNumber(), (*ArrayValue)[2]->AsNumber());
            }
        }

        return true;
    }

    // Applies every entry in the optional "params" object to the matching
    // input pin by name. Returns false (with OutErrorMessage set) only on the
    // one case that's a hard failure (an unresolvable class-reference param) -
    // pins with no matching name, or values that don't fit their pin's type,
    // are logged and skipped rather than failing the whole call.
    bool ApplyFunctionCallParams(UEdGraph* EventGraph, UK2Node_CallFunction* FunctionNode, const TSharedPtr<FJsonObject>& ParamsObj, FString& OutErrorMessage)
    {
        for (const TPair<FString, TSharedPtr<FJsonValue>>& Param : ParamsObj->Values)
        {
            UEdGraphPin* ParamPin = FUnrealMCPCommonUtils::FindPin(FunctionNode, Param.Key, EGPD_Input);
            if (!ParamPin)
            {
                UE_LOG(LogTemp, Warning, TEXT("Parameter pin '%s' not found"), *Param.Key);
                continue;
            }
            if (!ApplyOneFunctionCallParam(EventGraph, ParamPin, Param.Key, Param.Value, OutErrorMessage))
            {
                return false;
            }
        }
        return true;
    }
}


// Declare the log category
DEFINE_LOG_CATEGORY_STATIC(LogUnrealMCP, Log, All);

FUnrealMCPBlueprintNodeCommands::FUnrealMCPBlueprintNodeCommands()
{
    CommandMap.Add(TEXT("blueprint_authoring"), &FUnrealMCPAuthoringCommands::Execute);
    CommandMap.Add(TEXT("connect_blueprint_nodes"), [this](const TSharedPtr<FJsonObject>& P) { return HandleConnectBlueprintNodes(P); });
    CommandMap.Add(TEXT("add_blueprint_get_self_component_reference"), [this](const TSharedPtr<FJsonObject>& P) { return HandleAddBlueprintGetSelfComponentReference(P); });
    CommandMap.Add(TEXT("add_blueprint_event_node"), [this](const TSharedPtr<FJsonObject>& P) { return HandleAddBlueprintEvent(P); });
    CommandMap.Add(TEXT("add_blueprint_function_node"), [this](const TSharedPtr<FJsonObject>& P) { return HandleAddBlueprintFunctionCall(P); });
    CommandMap.Add(TEXT("add_blueprint_variable"), [this](const TSharedPtr<FJsonObject>& P) { return HandleAddBlueprintVariable(P); });
    CommandMap.Add(TEXT("add_blueprint_input_action_node"), [this](const TSharedPtr<FJsonObject>& P) { return HandleAddBlueprintInputActionNode(P); });
    CommandMap.Add(TEXT("add_blueprint_self_reference"), [this](const TSharedPtr<FJsonObject>& P) { return HandleAddBlueprintSelfReference(P); });
    CommandMap.Add(TEXT("find_blueprint_nodes"), [this](const TSharedPtr<FJsonObject>& P) { return HandleFindBlueprintNodes(P); });
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleCommand(const FString& CommandType, const TSharedPtr<FJsonObject>& Params)
{
    if (const FMCPCommandHandler* Handler = CommandMap.Find(CommandType))
    {
        return (*Handler)(Params);
    }
    return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Unknown blueprint node command: %s"), *CommandType));
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleConnectBlueprintNodes(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString SourceNodeId;
    if (!Params->TryGetStringField(TEXT("source_node_id"), SourceNodeId))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'source_node_id' parameter"));
    }

    FString TargetNodeId;
    if (!Params->TryGetStringField(TEXT("target_node_id"), TargetNodeId))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'target_node_id' parameter"));
    }

    FString SourcePinName;
    if (!Params->TryGetStringField(TEXT("source_pin"), SourcePinName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'source_pin' parameter"));
    }

    FString TargetPinName;
    if (!Params->TryGetStringField(TEXT("target_pin"), TargetPinName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'target_pin' parameter"));
    }

    // MakeArray element pins are literally named "[0]", "[1]", ... but the MCP
    // transport layer eats bracket-only strings (parsed as JSON arrays), so
    // accept the alternative spelling "idx:N" and normalize it here.
    auto NormalizePinName = [](FString& PinName)
    {
        if (PinName.StartsWith(TEXT("idx:")))
        {
            PinName = FString::Printf(TEXT("[%s]"), *PinName.Mid(4));
        }
    };
    NormalizePinName(SourcePinName);
    NormalizePinName(TargetPinName);

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Find the nodes - search every graph on this Blueprint (including
    // collapsed Composite sub-graphs), not just the main EventGraph, since
    // both nodes must live in the same graph to be connectable.
    UEdGraphNode* SourceNode = nullptr;
    UEdGraphNode* TargetNode = nullptr;
    UEdGraph* OwningGraph = nullptr;
    for (UEdGraph* Graph : CollectAllBlueprintGraphs(Blueprint))
    {
        UEdGraphNode* FoundSource = nullptr;
        UEdGraphNode* FoundTarget = nullptr;
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            // No else-if: source and target may be the SAME node (e.g. the
            // REMOVE_PIN/BREAK_PIN ops target a single node).
            if (Node->NodeGuid.ToString() == SourceNodeId)
            {
                FoundSource = Node;
            }
            if (Node->NodeGuid.ToString() == TargetNodeId)
            {
                FoundTarget = Node;
            }
        }
        if (FoundSource && FoundTarget)
        {
            SourceNode = FoundSource;
            TargetNode = FoundTarget;
            OwningGraph = Graph;
            break;
        }
    }

    if (!SourceNode || !TargetNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Source or target node not found (in the same graph)"));
    }

    // Piggyback ops (frozen Python schema): source_pin selects the op instead
    // of naming a real pin, source_node_id/target_node_id are often the same
    // node (the op's actual target). See each handler's own comment for what
    // it does and why it rides on this tool instead of getting a dedicated one.
    if (SourcePinName == TEXT("BREAK_PIN"))
    {
        return HandleBreakPinOp(Blueprint, TargetNode, TargetNodeId, TargetPinName);
    }
    if (SourcePinName == TEXT("SPLIT_PIN"))
    {
        return HandleSplitPinOp(Blueprint, OwningGraph, TargetNode, TargetNodeId, TargetPinName);
    }
    if (SourcePinName.StartsWith(TEXT("SET_DEFAULT:")))
    {
        return HandleSetDefaultOp(Blueprint, TargetNode, TargetNodeId, TargetPinName, SourcePinName.Mid(12));
    }
    if (SourcePinName == TEXT("DELETE_NODE"))
    {
        return HandleDeleteNodeOp(Blueprint, TargetNode, TargetNodeId);
    }
    if (SourcePinName == TEXT("REMOVE_PIN"))
    {
        return HandleRemovePinOp(Blueprint, TargetNode, TargetNodeId, TargetPinName);
    }

    // Connect the nodes
    if (FUnrealMCPCommonUtils::ConnectGraphNodes(OwningGraph, SourceNode, SourcePinName, TargetNode, TargetPinName))
    {
        // Mark the blueprint as modified
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("source_node_id"), SourceNodeId);
        ResultObj->SetStringField(TEXT("target_node_id"), TargetNodeId);
        return ResultObj;
    }

    return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to connect nodes"));
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleAddBlueprintGetSelfComponentReference(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString ComponentName;
    if (!Params->TryGetStringField(TEXT("component_name"), ComponentName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'component_name' parameter"));
    }

    // The Python tool schema is frozen per Claude session, so the optional
    // target graph rides along in component_name as "VarName@@GraphName".
    // This makes the tool usable for ANY member variable (widget-tree
    // variables like EquipSlotCAPE included), in any function graph.
    FString GraphFilter;
    {
        FString VarPart, GraphPart;
        if (ComponentName.Split(TEXT("@@"), &VarPart, &GraphPart))
        {
            ComponentName = VarPart;
            GraphFilter = GraphPart;
        }
    }

    // Get position parameters (optional)
    FVector2D NodePosition(0.0f, 0.0f);
    if (Params->HasField(TEXT("node_position")))
    {
        NodePosition = FUnrealMCPCommonUtils::GetVector2DFromJson(Params, TEXT("node_position"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get the target graph (specific graph when requested, else main EventGraph)
    UEdGraph* EventGraph = nullptr;
    if (!GraphFilter.IsEmpty())
    {
        for (UEdGraph* Graph : CollectAllBlueprintGraphs(Blueprint))
        {
            if (Graph && Graph->GetName().Equals(GraphFilter, ESearchCase::IgnoreCase))
            {
                EventGraph = Graph;
                break;
            }
        }
        if (!EventGraph)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Graph not found: %s"), *GraphFilter));
        }
    }
    else
    {
        EventGraph = FUnrealMCPCommonUtils::FindOrCreateEventGraph(Blueprint);
    }
    if (!EventGraph)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get event graph"));
    }
    
    // We'll skip component verification since the GetAllNodes API may have changed in UE5.5
    
    // Create the variable get node directly
    UK2Node_VariableGet* GetComponentNode = NewObject<UK2Node_VariableGet>(EventGraph);
    if (!GetComponentNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to create get component node"));
    }
    
    // Set up the variable reference properly for UE5.5
    FMemberReference& VarRef = GetComponentNode->VariableReference;
    VarRef.SetSelfMember(FName(*ComponentName));
    
    // Set node position
    GetComponentNode->NodePosX = NodePosition.X;
    GetComponentNode->NodePosY = NodePosition.Y;
    
    // Add to graph
    EventGraph->AddNode(GetComponentNode);
    GetComponentNode->CreateNewGuid();
    GetComponentNode->PostPlacedNewNode();
    GetComponentNode->AllocateDefaultPins();
    
    // Explicitly reconstruct node for UE5.5
    GetComponentNode->ReconstructNode();
    
    // Mark the blueprint as modified
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("node_id"), GetComponentNode->NodeGuid.ToString());
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleAddBlueprintEvent(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString EventName;
    if (!Params->TryGetStringField(TEXT("event_name"), EventName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'event_name' parameter"));
    }

    // Get position parameters (optional)
    FVector2D NodePosition(0.0f, 0.0f);
    if (Params->HasField(TEXT("node_position")))
    {
        NodePosition = FUnrealMCPCommonUtils::GetVector2DFromJson(Params, TEXT("node_position"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get the event graph
    UEdGraph* EventGraph = FUnrealMCPCommonUtils::FindOrCreateEventGraph(Blueprint);
    if (!EventGraph)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get event graph"));
    }

    // Create the event node
    UK2Node_Event* EventNode = FUnrealMCPCommonUtils::CreateEventNode(EventGraph, EventName, NodePosition);
    if (!EventNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to create event node"));
    }

    // Mark the blueprint as modified
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("node_id"), EventNode->NodeGuid.ToString());
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleAddBlueprintFunctionCall(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString FunctionName;
    if (!Params->TryGetStringField(TEXT("function_name"), FunctionName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'function_name' parameter"));
    }

    // Get position parameters (optional)
    FVector2D NodePosition(0.0f, 0.0f);
    if (Params->HasField(TEXT("node_position")))
    {
        NodePosition = FUnrealMCPCommonUtils::GetVector2DFromJson(Params, TEXT("node_position"));
    }

    // Check for target parameter (optional)
    FString Target;
    Params->TryGetStringField(TEXT("target"), Target);

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get the target graph - defaults to the main EventGraph, but an optional
    // 'graph_name' lets callers target a specific nested graph instead (e.g. a
    // collapsed Composite's BoundGraph), since new nodes can only be wired to
    // existing nodes that live in that exact same graph.
    UEdGraph* EventGraph = nullptr;
    FString GraphName;
    if (Params->TryGetStringField(TEXT("graph_name"), GraphName) && !GraphName.IsEmpty())
    {
        for (UEdGraph* Graph : CollectAllBlueprintGraphs(Blueprint))
        {
            if (Graph->GetName().Equals(GraphName, ESearchCase::IgnoreCase))
            {
                EventGraph = Graph;
                break;
            }
        }
        if (!EventGraph)
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Graph not found: %s"), *GraphName));
        }
    }
    else
    {
        EventGraph = FUnrealMCPCommonUtils::FindOrCreateEventGraph(Blueprint);
    }
    if (!EventGraph)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get event graph"));
    }

    // Piggyback ops for K2 node types that aren't UFunction calls, so they
    // can't go through the normal function-search path below.
    if (FunctionName.StartsWith(TEXT("CAST:")))
    {
        return HandleCastOp(EventGraph, Blueprint, FunctionName.Mid(5), NodePosition);
    }
    if (FunctionName == TEXT("BRANCH"))
    {
        return HandleBranchOp(EventGraph, Blueprint, NodePosition);
    }
    if (FunctionName.StartsWith(TEXT("SEQUENCE:")))
    {
        return HandleSequenceOp(EventGraph, Blueprint, FunctionName.Mid(9), NodePosition);
    }
    if (FunctionName.StartsWith(TEXT("GETVAR:")))
    {
        return HandleGetVarOp(EventGraph, Blueprint, FunctionName.Mid(7), NodePosition);
    }
    if (FunctionName.StartsWith(TEXT("SETVAR:")))
    {
        return HandleSetVarOp(EventGraph, Blueprint, FunctionName.Mid(7), NodePosition);
    }

    // Find the function
    UFunction* Function = nullptr;
    UK2Node_CallFunction* FunctionNode = nullptr;
    bool bTargetIsComponent = false;

    UE_LOG(LogTemp, Display, TEXT("Looking for function '%s' in target '%s'"),
           *FunctionName, Target.IsEmpty() ? TEXT("Blueprint") : *Target);

    if (!Target.IsEmpty())
    {
        if (UClass* TargetClass = ResolveTargetClassFromString(Blueprint, Target, bTargetIsComponent))
        {
            Function = FindFunctionOnClass(TargetClass, FunctionName, EventGraph, NodePosition, FunctionNode);
        }
    }

    // If we still haven't found the function, try in the blueprint's class
    if (!Function && !FunctionNode)
    {
        UE_LOG(LogTemp, Display, TEXT("Trying to find function in blueprint class"));
        Function = Blueprint->GeneratedClass->FindFunctionByName(*FunctionName);
    }

    // Create the function call node if we found the function
    if (Function && !FunctionNode)
    {
        FunctionNode = FUnrealMCPCommonUtils::CreateFunctionCallNode(EventGraph, Function, NodePosition);
    }

    if (!FunctionNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Function not found: %s in target %s"), *FunctionName, Target.IsEmpty() ? TEXT("Blueprint") : *Target));
    }

    if (bTargetIsComponent)
    {
        WireComponentSelfPin(EventGraph, FunctionNode, Target);
    }

    // Set parameters if provided
    if (Params->HasField(TEXT("params")))
    {
        const TSharedPtr<FJsonObject>* ParamsObj;
        if (Params->TryGetObjectField(TEXT("params"), ParamsObj))
        {
            FString ParamError;
            if (!ApplyFunctionCallParams(EventGraph, FunctionNode, *ParamsObj, ParamError))
            {
                return FUnrealMCPCommonUtils::CreateErrorResponse(ParamError);
            }
        }
    }

    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    return MakeNodeIdResponse(FunctionNode);
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleAddBlueprintVariable(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString VariableName;
    if (!Params->TryGetStringField(TEXT("variable_name"), VariableName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'variable_name' parameter"));
    }

    FString VariableType;
    if (!Params->TryGetStringField(TEXT("variable_type"), VariableType))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'variable_type' parameter"));
    }

    // Get optional parameters
    bool IsExposed = false;
    if (Params->HasField(TEXT("is_exposed")))
    {
        IsExposed = Params->GetBoolField(TEXT("is_exposed"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Create variable based on type
    FEdGraphPinType PinType;
    
    // Set up pin type based on variable_type string
    if (VariableType == TEXT("Boolean"))
    {
        PinType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
    }
    else if (VariableType == TEXT("Integer") || VariableType == TEXT("Int"))
    {
        PinType.PinCategory = UEdGraphSchema_K2::PC_Int;
    }
    else if (VariableType == TEXT("Float"))
    {
        PinType.PinCategory = UEdGraphSchema_K2::PC_Float;
    }
    else if (VariableType == TEXT("String"))
    {
        PinType.PinCategory = UEdGraphSchema_K2::PC_String;
    }
    else if (VariableType == TEXT("Vector"))
    {
        PinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
        PinType.PinSubCategoryObject = TBaseStructure<FVector>::Get();
    }
    else if (VariableType == TEXT("Rotator"))
    {
        PinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
        PinType.PinSubCategoryObject = TBaseStructure<FRotator>::Get();
    }
    else if (VariableType == TEXT("Transform"))
    {
        PinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
        PinType.PinSubCategoryObject = TBaseStructure<FTransform>::Get();
    }
    else
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Unsupported variable type: %s"), *VariableType));
    }

    // Create the variable
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, FName(*VariableName), PinType);

    // Set variable properties
    FBPVariableDescription* NewVar = nullptr;
    for (FBPVariableDescription& Variable : Blueprint->NewVariables)
    {
        if (Variable.VarName == FName(*VariableName))
        {
            NewVar = &Variable;
            break;
        }
    }

    if (NewVar)
    {
        // Set exposure in editor
        if (IsExposed)
        {
            NewVar->PropertyFlags |= CPF_Edit;
        }
    }

    // Mark the blueprint as modified
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("variable_name"), VariableName);
    ResultObj->SetStringField(TEXT("variable_type"), VariableType);
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleAddBlueprintInputActionNode(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString ActionName;
    if (!Params->TryGetStringField(TEXT("action_name"), ActionName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'action_name' parameter"));
    }

    // Get position parameters (optional)
    FVector2D NodePosition(0.0f, 0.0f);
    if (Params->HasField(TEXT("node_position")))
    {
        NodePosition = FUnrealMCPCommonUtils::GetVector2DFromJson(Params, TEXT("node_position"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get the event graph
    UEdGraph* EventGraph = FUnrealMCPCommonUtils::FindOrCreateEventGraph(Blueprint);
    if (!EventGraph)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get event graph"));
    }

    // Create the input action node
    UK2Node_InputAction* InputActionNode = FUnrealMCPCommonUtils::CreateInputActionNode(EventGraph, ActionName, NodePosition);
    if (!InputActionNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to create input action node"));
    }

    // Mark the blueprint as modified
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("node_id"), InputActionNode->NodeGuid.ToString());
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleAddBlueprintSelfReference(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    // Get position parameters (optional)
    FVector2D NodePosition(0.0f, 0.0f);
    if (Params->HasField(TEXT("node_position")))
    {
        NodePosition = FUnrealMCPCommonUtils::GetVector2DFromJson(Params, TEXT("node_position"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get the event graph
    UEdGraph* EventGraph = FUnrealMCPCommonUtils::FindOrCreateEventGraph(Blueprint);
    if (!EventGraph)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get event graph"));
    }

    // Create the self node
    UK2Node_Self* SelfNode = FUnrealMCPCommonUtils::CreateSelfReferenceNode(EventGraph, NodePosition);
    if (!SelfNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to create self node"));
    }

    // Mark the blueprint as modified
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("node_id"), SelfNode->NodeGuid.ToString());
    return ResultObj;
}

namespace
{
    // One matcher per node_type, each appending (Node, GraphName) pairs to
    // OutMatches for every node across GraphsToSearch that satisfies
    // SearchTerm. Split out of what used to be one long if/else-if chain
    // inline in HandleFindBlueprintNodes.

    void MatchEventNodes(const TArray<UEdGraph*>& GraphsToSearch, const FString& EventName, TArray<TPair<UEdGraphNode*, FString>>& OutMatches)
    {
        for (UEdGraph* Graph : GraphsToSearch)
        {
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                UK2Node_Event* EventNode = Cast<UK2Node_Event>(Node);
                if (EventNode && EventNode->EventReference.GetMemberName() == FName(*EventName))
                {
                    OutMatches.Emplace(EventNode, Graph->GetName());
                }
            }
        }
    }

    // Matches either the function's internal member name (e.g.
    // AddMappingContext) or its display name (e.g. "Setup Widgets Client"),
    // since callers may not know the exact UFunction name.
    void MatchFunctionNodes(const TArray<UEdGraph*>& GraphsToSearch, const FString& FunctionName, TArray<TPair<UEdGraphNode*, FString>>& OutMatches)
    {
        for (UEdGraph* Graph : GraphsToSearch)
        {
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                UK2Node_CallFunction* FuncNode = Cast<UK2Node_CallFunction>(Node);
                if (!FuncNode)
                {
                    continue;
                }
                const bool bMatches = FuncNode->FunctionReference.GetMemberName() == FName(*FunctionName) ||
                    FuncNode->GetNodeTitle(ENodeTitleType::ListView).ToString().Equals(FunctionName, ESearchCase::IgnoreCase);
                if (bMatches)
                {
                    OutMatches.Emplace(FuncNode, Graph->GetName());
                }
            }
        }
    }

    void MatchVariableNodes(const TArray<UEdGraph*>& GraphsToSearch, const FString& VarName, TArray<TPair<UEdGraphNode*, FString>>& OutMatches)
    {
        for (UEdGraph* Graph : GraphsToSearch)
        {
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                if (UK2Node_VariableGet* VarNode = Cast<UK2Node_VariableGet>(Node))
                {
                    if (VarNode->VariableReference.GetMemberName() == FName(*VarName))
                    {
                        OutMatches.Emplace(VarNode, Graph->GetName());
                    }
                }
                else if (UK2Node_VariableSet* SetNode = Cast<UK2Node_VariableSet>(Node))
                {
                    if (SetNode->VariableReference.GetMemberName() == FName(*VarName))
                    {
                        OutMatches.Emplace(SetNode, Graph->GetName());
                    }
                }
            }
        }
    }

    // Broad diagnostic fallback: substring match against every node's display
    // title, across every node class - useful when you don't know which
    // specific K2Node type implements some piece of logic. Search=="*" lists
    // every node - combined with graph_name this dumps a whole graph, the
    // closest MCP equivalent of reading the graph in the editor.
    void MatchAnyNodes(const TArray<UEdGraph*>& GraphsToSearch, const FString& Search, TArray<TPair<UEdGraphNode*, FString>>& OutMatches)
    {
        const bool bMatchAll = Search == TEXT("*");
        for (UEdGraph* Graph : GraphsToSearch)
        {
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                if (Node && (bMatchAll || Node->GetNodeTitle(ENodeTitleType::ListView).ToString().Contains(Search)))
                {
                    OutMatches.Emplace(Node, Graph->GetName());
                }
            }
        }
    }
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintNodeCommands::HandleFindBlueprintNodes(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString NodeType;
    if (!Params->TryGetStringField(TEXT("node_type"), NodeType))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'node_type' parameter"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Search across every graph on this Blueprint, not just the main
    // EventGraph - visibility bindings and other logic often live in
    // separate Function/Macro graphs (e.g. a UMG "Get XVisibility" bound
    // function) or inside collapsed Composite nodes, which the main
    // EventGraph alone would miss entirely. Optional graph_name restricts
    // the search to one graph by name (case-insensitive).
    TArray<UEdGraph*> GraphsToSearch = CollectAllBlueprintGraphs(Blueprint);

    FString GraphFilter;
    if (Params->TryGetStringField(TEXT("graph_name"), GraphFilter) && !GraphFilter.IsEmpty())
    {
        GraphsToSearch.RemoveAll([&GraphFilter](UEdGraph* Graph)
        {
            return !Graph || !Graph->GetName().Equals(GraphFilter, ESearchCase::IgnoreCase);
        });
    }

    if (GraphsToSearch.Num() == 0)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get any graph for this Blueprint (check graph_name filter)"));
    }

    TArray<TPair<UEdGraphNode*, FString>> Matches;

    if (NodeType == TEXT("Event"))
    {
        FString EventName;
        if (!Params->TryGetStringField(TEXT("event_name"), EventName))
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'event_name' parameter for Event node search"));
        }
        MatchEventNodes(GraphsToSearch, EventName, Matches);
    }
    else if (NodeType == TEXT("Function"))
    {
        FString FunctionName;
        if (!Params->TryGetStringField(TEXT("event_name"), FunctionName))
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'event_name' parameter for Function node search"));
        }
        MatchFunctionNodes(GraphsToSearch, FunctionName, Matches);
    }
    else if (NodeType == TEXT("Variable"))
    {
        FString VarName;
        if (!Params->TryGetStringField(TEXT("event_name"), VarName))
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'event_name' parameter for Variable node search"));
        }
        MatchVariableNodes(GraphsToSearch, VarName, Matches);
    }
    else if (NodeType == TEXT("Any"))
    {
        FString Search;
        if (!Params->TryGetStringField(TEXT("event_name"), Search))
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'event_name' parameter for Any node search"));
        }
        MatchAnyNodes(GraphsToSearch, Search, Matches);
    }

    // Token economy: detail defaults to "summary" ({guid, title, graph} only) -
    // pass detail="full" to additionally get exec_pins/data_pins with linked_to
    // chains for every matched node, which is what actually costs tokens.
    // limit/offset default to returning everything in summary mode (entries are
    // tiny), but default to a cap of 20 in full mode so an unbounded "*" search
    // doesn't dump an entire graph's wiring by accident.
    FString Detail;
    Params->TryGetStringField(TEXT("detail"), Detail);
    const bool bFullDetail = Detail.Equals(TEXT("full"), ESearchCase::IgnoreCase);

    const int32 TotalCount = Matches.Num();
    double OffsetD = 0.0;
    Params->TryGetNumberField(TEXT("offset"), OffsetD);
    const int32 Offset = FMath::Clamp((int32)OffsetD, 0, TotalCount);

    double LimitD = 0.0;
    const bool bHasLimit = Params->TryGetNumberField(TEXT("limit"), LimitD);
    const int32 DefaultLimit = bFullDetail ? 20 : TotalCount;
    const int32 Limit = bHasLimit ? FMath::Clamp((int32)LimitD, 0, TotalCount - Offset) : FMath::Min(DefaultLimit, TotalCount - Offset);

    TArray<TSharedPtr<FJsonValue>> NodesArray;
    for (int32 i = Offset; i < Offset + Limit; ++i)
    {
        NodesArray.Add(MakeShared<FJsonValueObject>(FUnrealMCPCommonUtils::NodeToJson(Matches[i].Key, Matches[i].Value, bFullDetail)));
    }

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetArrayField(TEXT("nodes"), NodesArray);
    ResultObj->SetNumberField(TEXT("total_count"), TotalCount);
    ResultObj->SetNumberField(TEXT("returned_count"), NodesArray.Num());
    ResultObj->SetNumberField(TEXT("offset"), Offset);
    ResultObj->SetBoolField(TEXT("has_more"), (Offset + NodesArray.Num()) < TotalCount);
    return ResultObj;
}
