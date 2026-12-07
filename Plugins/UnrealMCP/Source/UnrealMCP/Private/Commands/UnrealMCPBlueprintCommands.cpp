#include "Commands/UnrealMCPBlueprintCommands.h"
#include "Commands/UnrealMCPCommonUtils.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Factories/BlueprintFactory.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_Event.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "UObject/Field.h"
#include "UObject/FieldPath.h"
#include "Misc/PackageName.h"
#include "Materials/MaterialInterface.h"
#include "EditorAssetLibrary.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "WidgetBlueprint.h"
#include "Engine/DataTable.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Components/PanelWidget.h"

FUnrealMCPBlueprintCommands::FUnrealMCPBlueprintCommands()
{
    CommandMap.Add(TEXT("create_blueprint"), [this](const TSharedPtr<FJsonObject>& P) { return HandleCreateBlueprint(P); });
    CommandMap.Add(TEXT("add_component_to_blueprint"), [this](const TSharedPtr<FJsonObject>& P) { return HandleAddComponentToBlueprint(P); });
    CommandMap.Add(TEXT("set_component_property"), [this](const TSharedPtr<FJsonObject>& P) { return HandleSetComponentProperty(P); });
    CommandMap.Add(TEXT("set_physics_properties"), [this](const TSharedPtr<FJsonObject>& P) { return HandleSetPhysicsProperties(P); });
    CommandMap.Add(TEXT("compile_blueprint"), [this](const TSharedPtr<FJsonObject>& P) { return HandleCompileBlueprint(P); });
    CommandMap.Add(TEXT("spawn_blueprint_actor"), [this](const TSharedPtr<FJsonObject>& P) { return HandleSpawnBlueprintActor(P); });
    CommandMap.Add(TEXT("set_blueprint_property"), [this](const TSharedPtr<FJsonObject>& P) { return HandleSetBlueprintProperty(P); });
    CommandMap.Add(TEXT("set_static_mesh_properties"), [this](const TSharedPtr<FJsonObject>& P) { return HandleSetStaticMeshProperties(P); });
    CommandMap.Add(TEXT("set_pawn_properties"), [this](const TSharedPtr<FJsonObject>& P) { return HandleSetPawnProperties(P); });
    CommandMap.Add(TEXT("get_blueprint_components"), [this](const TSharedPtr<FJsonObject>& P) { return HandleGetBlueprintComponents(P); });
    CommandMap.Add(TEXT("get_blueprint_variables"), [this](const TSharedPtr<FJsonObject>& P) { return HandleGetBlueprintVariables(P); });
    CommandMap.Add(TEXT("get_data_asset_properties"), [this](const TSharedPtr<FJsonObject>& P) { return HandleGetDataAssetProperties(P); });
    CommandMap.Add(TEXT("set_data_asset_properties"), [this](const TSharedPtr<FJsonObject>& P) { return HandleSetDataAssetProperties(P); });
    CommandMap.Add(TEXT("duplicate_asset"), [this](const TSharedPtr<FJsonObject>& P) { return HandleDuplicateAsset(P); });
    CommandMap.Add(TEXT("list_blueprint_functions"), [this](const TSharedPtr<FJsonObject>& P) { return HandleListBlueprintFunctions(P); });
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleCommand(const FString& CommandType, const TSharedPtr<FJsonObject>& Params)
{
    if (const FMCPCommandHandler* Handler = CommandMap.Find(CommandType))
    {
        return (*Handler)(Params);
    }
    return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Unknown blueprint command: %s"), *CommandType));
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleCreateBlueprint(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'name' parameter"));
    }

    // Check if blueprint already exists
    FString PackagePath = TEXT("/Game/Blueprints/");
    FString AssetName = BlueprintName;
    if (UEditorAssetLibrary::DoesAssetExist(PackagePath + AssetName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint already exists: %s"), *BlueprintName));
    }

    // Resolve reflected class names, optional C++ prefixes, and full class paths.
    // Never substitute Actor when the requested parent is invalid.
    FString ParentClass;
    if (!Params->TryGetStringField(TEXT("parent_class"), ParentClass) ||
        ParentClass.TrimStartAndEnd().IsEmpty())
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing or empty 'parent_class' parameter"));
    }

    const FString ClassPath = FPackageName::ExportTextPathToObjectPath(ParentClass.TrimStartAndEnd());
    UClass* SelectedParentClass = nullptr;
    if (ClassPath.StartsWith(TEXT("/")))
    {
        SelectedParentClass = LoadClass<UObject>(nullptr, *ClassPath);
    }
    else
    {
        TArray<FString> ClassNames;
        ClassNames.Add(ClassPath);
        // Try the exact reflected name first (ActorComponent must not lose its A).
        if (ClassPath.Len() > 1 &&
            (ClassPath[0] == TEXT('A') || ClassPath[0] == TEXT('U')) &&
            FChar::IsUpper(ClassPath[1]))
        {
            ClassNames.Add(ClassPath.Mid(1));
        }

        for (const FString& ClassName : ClassNames)
        {
            SelectedParentClass = LoadClass<UObject>(nullptr, *FString::Printf(TEXT("/Script/Engine.%s"), *ClassName));
            if (!SelectedParentClass)
            {
                SelectedParentClass = LoadClass<UObject>(nullptr, *FString::Printf(TEXT("/Script/Game.%s"), *ClassName));
            }
            if (SelectedParentClass)
            {
                break;
            }
        }
    }

    if (!SelectedParentClass)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(
            TEXT("Could not resolve Blueprint parent class '%s'. Use a reflected class name or full class path (for example /Script/Engine.ActorComponent)."), *ParentClass));
    }
    if (!SelectedParentClass->IsChildOf(UObject::StaticClass()) ||
        !FKismetEditorUtilities::CanCreateBlueprintOfClass(SelectedParentClass))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(
            TEXT("Class '%s' is not a valid Blueprint parent."), *SelectedParentClass->GetPathName()));
    }

    UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
    Factory->ParentClass = SelectedParentClass;

    // Create the blueprint
    UPackage* Package = CreatePackage(*(PackagePath + AssetName));
    UBlueprint* NewBlueprint = Cast<UBlueprint>(Factory->FactoryCreateNew(UBlueprint::StaticClass(), Package, *AssetName, RF_Standalone | RF_Public, nullptr, GWarn));

    if (NewBlueprint)
    {
        // Notify the asset registry
        FAssetRegistryModule::AssetCreated(NewBlueprint);

        // Mark the package dirty
        Package->MarkPackageDirty();

        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("name"), AssetName);
        ResultObj->SetStringField(TEXT("path"), PackagePath + AssetName);
        ResultObj->SetStringField(TEXT("parent_class"), NewBlueprint->ParentClass->GetPathName());
        return ResultObj;
    }

    return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to create blueprint"));
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleAddComponentToBlueprint(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString ComponentType;
    if (!Params->TryGetStringField(TEXT("component_type"), ComponentType))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'type' parameter"));
    }

    FString ComponentName;
    if (!Params->TryGetStringField(TEXT("component_name"), ComponentName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'name' parameter"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Create the component - dynamically find the component class by name
    UClass* ComponentClass = nullptr;

    // Try to find the class with exact name first
    ComponentClass = FindFirstObject<UClass>(*ComponentType);

    // If not found, try with "Component" suffix
    if (!ComponentClass && !ComponentType.EndsWith(TEXT("Component")))
    {
        FString ComponentTypeWithSuffix = ComponentType + TEXT("Component");
        ComponentClass = FindFirstObject<UClass>(*ComponentTypeWithSuffix);
    }

    // If still not found, try with "U" prefix
    if (!ComponentClass && !ComponentType.StartsWith(TEXT("U")))
    {
        FString ComponentTypeWithPrefix = TEXT("U") + ComponentType;
        ComponentClass = FindFirstObject<UClass>(*ComponentTypeWithPrefix);

        // Try with both prefix and suffix
        if (!ComponentClass && !ComponentType.EndsWith(TEXT("Component")))
        {
            FString ComponentTypeWithBoth = TEXT("U") + ComponentType + TEXT("Component");
            ComponentClass = FindFirstObject<UClass>(*ComponentTypeWithBoth);
        }
    }
    
    // Verify that the class is a valid component type
    if (!ComponentClass || !ComponentClass->IsChildOf(UActorComponent::StaticClass()))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Unknown component type: %s"), *ComponentType));
    }

    // Add the component to the blueprint
    USCS_Node* NewNode = Blueprint->SimpleConstructionScript->CreateNode(ComponentClass, *ComponentName);
    if (NewNode)
    {
        // Set transform if provided
        USceneComponent* SceneComponent = Cast<USceneComponent>(NewNode->ComponentTemplate);
        if (SceneComponent)
        {
            if (Params->HasField(TEXT("location")))
            {
                SceneComponent->SetRelativeLocation(FUnrealMCPCommonUtils::GetVectorFromJson(Params, TEXT("location")));
            }
            if (Params->HasField(TEXT("rotation")))
            {
                SceneComponent->SetRelativeRotation(FUnrealMCPCommonUtils::GetRotatorFromJson(Params, TEXT("rotation")));
            }
            if (Params->HasField(TEXT("scale")))
            {
                SceneComponent->SetRelativeScale3D(FUnrealMCPCommonUtils::GetVectorFromJson(Params, TEXT("scale")));
            }
        }

        // Add to root if no parent specified
        Blueprint->SimpleConstructionScript->AddNode(NewNode);

        // Compile the blueprint
        FKismetEditorUtilities::CompileBlueprint(Blueprint);

        TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
        ResultObj->SetStringField(TEXT("component_name"), ComponentName);
        ResultObj->SetStringField(TEXT("component_type"), ComponentType);
        return ResultObj;
    }

    return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to add component to blueprint"));
}

namespace
{
    // Spring Arm components (and similar) sometimes reject the generic struct
    // path below for Vector/Rotator properties, so they get their own minimal
    // float/bool/Vector/Rotator setter, wrapped in a Modify()/PostEditChange()
    // scope guard the generic path doesn't need.
    bool TrySetSpringArmProperty(UObject* ComponentTemplate, FProperty* Property, const TSharedPtr<FJsonValue>& JsonValue)
    {
        struct FScopeGuard
        {
            UObject* Object;
            FScopeGuard(UObject* InObject) : Object(InObject) { if (Object) Object->Modify(); }
            ~FScopeGuard() { if (Object) Object->PostEditChange(); }
        } ScopeGuard(ComponentTemplate);

        if (FFloatProperty* FloatProp = CastField<FFloatProperty>(Property))
        {
            if (JsonValue->Type != EJson::Number) return false;
            FloatProp->SetPropertyValue_InContainer(ComponentTemplate, JsonValue->AsNumber());
            return true;
        }
        if (FBoolProperty* BoolProp = CastField<FBoolProperty>(Property))
        {
            if (JsonValue->Type != EJson::Boolean) return false;
            BoolProp->SetPropertyValue_InContainer(ComponentTemplate, JsonValue->AsBool());
            return true;
        }
        if (FStructProperty* StructProp = CastField<FStructProperty>(Property))
        {
            if (JsonValue->Type != EJson::Array || JsonValue->AsArray().Num() != 3)
            {
                return false;
            }
            const TArray<TSharedPtr<FJsonValue>>& Arr = JsonValue->AsArray();
            void* PropertyAddr = StructProp->ContainerPtrToValuePtr<void>(ComponentTemplate);
            if (StructProp->Struct == TBaseStructure<FVector>::Get())
            {
                FVector Vec(Arr[0]->AsNumber(), Arr[1]->AsNumber(), Arr[2]->AsNumber());
                StructProp->CopySingleValue(PropertyAddr, &Vec);
                return true;
            }
            if (StructProp->Struct == TBaseStructure<FRotator>::Get())
            {
                FRotator Rot(Arr[0]->AsNumber(), Arr[1]->AsNumber(), Arr[2]->AsNumber());
                StructProp->CopySingleValue(PropertyAddr, &Rot);
                return true;
            }
        }
        return false;
    }

    // Vector struct properties get array/scalar JSON handling here; every
    // other struct type falls back to FUnrealMCPCommonUtils::SetObjectProperty
    // (ImportText-based, handles arbitrary structs from a formatted string).
    bool TrySetStructProperty(UObject* ComponentTemplate, FStructProperty* StructProp, const FString& PropertyName, const TSharedPtr<FJsonValue>& JsonValue, FString& OutError)
    {
        if (StructProp->Struct != TBaseStructure<FVector>::Get())
        {
            return FUnrealMCPCommonUtils::SetObjectProperty(ComponentTemplate, PropertyName, JsonValue, OutError);
        }

        void* PropertyAddr = StructProp->ContainerPtrToValuePtr<void>(ComponentTemplate);
        if (JsonValue->Type == EJson::Array)
        {
            const TArray<TSharedPtr<FJsonValue>>& Arr = JsonValue->AsArray();
            if (Arr.Num() != 3)
            {
                OutError = FString::Printf(TEXT("Vector property requires 3 values, got %d"), Arr.Num());
                return false;
            }
            FVector Vec(Arr[0]->AsNumber(), Arr[1]->AsNumber(), Arr[2]->AsNumber());
            StructProp->CopySingleValue(PropertyAddr, &Vec);
            return true;
        }
        if (JsonValue->Type == EJson::Number)
        {
            // Scalar input sets all three components to the same value.
            const float Value = JsonValue->AsNumber();
            FVector Vec(Value, Value, Value);
            StructProp->CopySingleValue(PropertyAddr, &Vec);
            return true;
        }
        OutError = TEXT("Vector property requires either a single number or array of 3 numbers");
        return false;
    }

    bool TrySetEnumProperty(UObject* ComponentTemplate, FEnumProperty* EnumProp, const FString& PropertyName, const TSharedPtr<FJsonValue>& JsonValue, FString& OutError)
    {
        if (JsonValue->Type == EJson::Number)
        {
            EnumProp->GetUnderlyingProperty()->SetIntPropertyValue(ComponentTemplate, (int64)JsonValue->AsNumber());
            return true;
        }
        if (JsonValue->Type != EJson::String)
        {
            OutError = TEXT("Enum property requires either a string name or integer value");
            return false;
        }

        UEnum* Enum = EnumProp->GetEnum();
        if (!Enum)
        {
            OutError = TEXT("Enum object is NULL");
            return false;
        }
        const FString EnumValueName = JsonValue->AsString();
        const int64 EnumValue = Enum->GetValueByNameString(EnumValueName);
        if (EnumValue == INDEX_NONE)
        {
            OutError = FString::Printf(TEXT("Invalid enum value '%s' for property %s"), *EnumValueName, *PropertyName);
            return false;
        }
        EnumProp->GetUnderlyingProperty()->SetIntPropertyValue(ComponentTemplate, EnumValue);
        return true;
    }

    bool TrySetNumericProperty(UObject* ComponentTemplate, FNumericProperty* NumericProp, const TSharedPtr<FJsonValue>& JsonValue, FString& OutError)
    {
        if (JsonValue->Type != EJson::Number)
        {
            OutError = TEXT("Numeric property requires a number value");
            return false;
        }
        const double Value = JsonValue->AsNumber();
        if (NumericProp->IsInteger())
        {
            NumericProp->SetIntPropertyValue(ComponentTemplate, (int64)Value);
            return true;
        }
        if (NumericProp->IsFloatingPoint())
        {
            NumericProp->SetFloatingPointPropertyValue(ComponentTemplate, Value);
            return true;
        }
        OutError = TEXT("Unsupported numeric property");
        return false;
    }

    // Dispatches by property category (struct/enum/numeric/everything else)
    // for the general (non-Spring-Arm) path.
    bool SetGeneralComponentProperty(UObject* ComponentTemplate, FProperty* Property, const FString& PropertyName, const TSharedPtr<FJsonValue>& JsonValue, FString& OutError)
    {
        if (FStructProperty* StructProp = CastField<FStructProperty>(Property))
        {
            return TrySetStructProperty(ComponentTemplate, StructProp, PropertyName, JsonValue, OutError);
        }
        if (FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
        {
            return TrySetEnumProperty(ComponentTemplate, EnumProp, PropertyName, JsonValue, OutError);
        }
        if (FNumericProperty* NumericProp = CastField<FNumericProperty>(Property))
        {
            return TrySetNumericProperty(ComponentTemplate, NumericProp, JsonValue, OutError);
        }
        return FUnrealMCPCommonUtils::SetObjectProperty(ComponentTemplate, PropertyName, JsonValue, OutError);
    }
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleSetComponentProperty(const TSharedPtr<FJsonObject>& Params)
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

    FString PropertyName;
    if (!Params->TryGetStringField(TEXT("property_name"), PropertyName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'property_name' parameter"));
    }

    if (!Params->HasField(TEXT("property_value")))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'property_value' parameter"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }
    if (!Blueprint->SimpleConstructionScript)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Invalid blueprint construction script"));
    }

    // Find the component
    USCS_Node* ComponentNode = nullptr;
    for (USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
    {
        if (Node && Node->GetVariableName().ToString() == ComponentName)
        {
            ComponentNode = Node;
            break;
        }
    }
    if (!ComponentNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Component not found: %s"), *ComponentName));
    }

    UObject* ComponentTemplate = ComponentNode->ComponentTemplate;
    if (!ComponentTemplate)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Invalid component template"));
    }

    FProperty* Property = FindFProperty<FProperty>(ComponentTemplate->GetClass(), *PropertyName);
    if (!Property)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(
            FString::Printf(TEXT("Property %s not found on component %s"), *PropertyName, *ComponentName));
    }

    TSharedPtr<FJsonValue> JsonValue = Params->Values.FindRef(TEXT("property_value"));
    bool bSuccess = false;
    FString ErrorMessage;

    try
    {
        // Spring Arm (and similarly-behaved) components take a narrower,
        // dedicated path first; fall through to the general dispatcher if
        // that path doesn't recognize the property type/value shape.
        if (ComponentTemplate->GetClass()->GetName().Contains(TEXT("SpringArm")))
        {
            bSuccess = TrySetSpringArmProperty(ComponentTemplate, Property, JsonValue);
            if (!bSuccess)
            {
                ErrorMessage = FString::Printf(TEXT("Failed to set SpringArm property %s"), *PropertyName);
            }
        }
        else
        {
            bSuccess = SetGeneralComponentProperty(ComponentTemplate, Property, PropertyName, JsonValue, ErrorMessage);
        }
    }
    catch (const std::exception& Ex)
    {
        UE_LOG(LogTemp, Error, TEXT("SetComponentProperty - EXCEPTION setting %s: %s"), *PropertyName, ANSI_TO_TCHAR(Ex.what()));
        return FUnrealMCPCommonUtils::CreateErrorResponse(
            FString::Printf(TEXT("Exception while setting property %s: %s"), *PropertyName, ANSI_TO_TCHAR(Ex.what())));
    }
    catch (...)
    {
        UE_LOG(LogTemp, Error, TEXT("SetComponentProperty - UNKNOWN EXCEPTION setting %s"), *PropertyName);
        return FUnrealMCPCommonUtils::CreateErrorResponse(
            FString::Printf(TEXT("Unknown exception while setting property %s"), *PropertyName));
    }

    if (!bSuccess)
    {
        UE_LOG(LogTemp, Error, TEXT("SetComponentProperty - Failed to set %s on %s: %s"), *PropertyName, *ComponentName, *ErrorMessage);
        return FUnrealMCPCommonUtils::CreateErrorResponse(ErrorMessage);
    }

    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("component"), ComponentName);
    ResultObj->SetStringField(TEXT("property"), PropertyName);
    ResultObj->SetBoolField(TEXT("success"), true);
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleSetPhysicsProperties(const TSharedPtr<FJsonObject>& Params)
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

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Find the component
    USCS_Node* ComponentNode = nullptr;
    for (USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
    {
        if (Node && Node->GetVariableName().ToString() == ComponentName)
        {
            ComponentNode = Node;
            break;
        }
    }

    if (!ComponentNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Component not found: %s"), *ComponentName));
    }

    UPrimitiveComponent* PrimComponent = Cast<UPrimitiveComponent>(ComponentNode->ComponentTemplate);
    if (!PrimComponent)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Component is not a primitive component"));
    }

    // Set physics properties
    if (Params->HasField(TEXT("simulate_physics")))
    {
        PrimComponent->SetSimulatePhysics(Params->GetBoolField(TEXT("simulate_physics")));
    }

    if (Params->HasField(TEXT("mass")))
    {
        float Mass = Params->GetNumberField(TEXT("mass"));
        // In UE5.5, use proper overrideMass instead of just scaling
        PrimComponent->SetMassOverrideInKg(NAME_None, Mass);
        UE_LOG(LogTemp, Display, TEXT("Set mass for component %s to %f kg"), *ComponentName, Mass);
    }

    if (Params->HasField(TEXT("linear_damping")))
    {
        PrimComponent->SetLinearDamping(Params->GetNumberField(TEXT("linear_damping")));
    }

    if (Params->HasField(TEXT("angular_damping")))
    {
        PrimComponent->SetAngularDamping(Params->GetNumberField(TEXT("angular_damping")));
    }

    // Mark the blueprint as modified
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("component"), ComponentName);
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleCompileBlueprint(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Compile the blueprint and capture the real compiler output instead of assuming success
    FCompilerResultsLog ResultsLog;
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::None, &ResultsLog);

    TArray<TSharedPtr<FJsonValue>> ErrorArray;
    TArray<TSharedPtr<FJsonValue>> WarningArray;
    for (const TSharedRef<FTokenizedMessage>& Message : ResultsLog.Messages)
    {
        FString MessageText = Message->ToText().ToString();
        if (Message->GetSeverity() == EMessageSeverity::Error)
        {
            ErrorArray.Add(MakeShared<FJsonValueString>(MessageText));
        }
        else if (Message->GetSeverity() == EMessageSeverity::Warning)
        {
            WarningArray.Add(MakeShared<FJsonValueString>(MessageText));
        }
    }

    bool bCompiledSuccessfully = Blueprint->Status != BS_Error && ErrorArray.Num() == 0;

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("name"), BlueprintName);
    ResultObj->SetBoolField(TEXT("compiled"), bCompiledSuccessfully);
    ResultObj->SetArrayField(TEXT("errors"), ErrorArray);
    ResultObj->SetArrayField(TEXT("warnings"), WarningArray);
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleSpawnBlueprintActor(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString ActorName;
    if (!Params->TryGetStringField(TEXT("actor_name"), ActorName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'actor_name' parameter"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get transform parameters
    FVector Location(0.0f, 0.0f, 0.0f);
    FRotator Rotation(0.0f, 0.0f, 0.0f);

    if (Params->HasField(TEXT("location")))
    {
        Location = FUnrealMCPCommonUtils::GetVectorFromJson(Params, TEXT("location"));
    }
    if (Params->HasField(TEXT("rotation")))
    {
        Rotation = FUnrealMCPCommonUtils::GetRotatorFromJson(Params, TEXT("rotation"));
    }

    // Spawn the actor
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get editor world"));
    }

    FTransform SpawnTransform;
    SpawnTransform.SetLocation(Location);
    SpawnTransform.SetRotation(FQuat(Rotation));

    AActor* NewActor = World->SpawnActor<AActor>(Blueprint->GeneratedClass, SpawnTransform);
    if (NewActor)
    {
        NewActor->SetActorLabel(*ActorName);
        return FUnrealMCPCommonUtils::ActorToJsonObject(NewActor, true);
    }

    return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to spawn blueprint actor"));
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleSetBlueprintProperty(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    FString PropertyName;
    if (!Params->TryGetStringField(TEXT("property_name"), PropertyName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'property_name' parameter"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get the default object
    UObject* DefaultObject = Blueprint->GeneratedClass->GetDefaultObject();
    if (!DefaultObject)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get default object"));
    }

    // Set the property value
    if (Params->HasField(TEXT("property_value")))
    {
        TSharedPtr<FJsonValue> JsonValue = Params->Values.FindRef(TEXT("property_value"));
        
        FString ErrorMessage;
        if (FUnrealMCPCommonUtils::SetObjectProperty(DefaultObject, PropertyName, JsonValue, ErrorMessage))
        {
            // Mark the blueprint as modified
            FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

            TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
            ResultObj->SetStringField(TEXT("property"), PropertyName);
            ResultObj->SetBoolField(TEXT("success"), true);
            return ResultObj;
        }
        else
        {
            return FUnrealMCPCommonUtils::CreateErrorResponse(ErrorMessage);
        }
    }

    return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'property_value' parameter"));
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleSetStaticMeshProperties(const TSharedPtr<FJsonObject>& Params)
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

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Find the component
    USCS_Node* ComponentNode = nullptr;
    for (USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
    {
        if (Node && Node->GetVariableName().ToString() == ComponentName)
        {
            ComponentNode = Node;
            break;
        }
    }

    if (!ComponentNode)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Component not found: %s"), *ComponentName));
    }

    UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(ComponentNode->ComponentTemplate);
    if (!MeshComponent)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Component is not a static mesh component"));
    }

    // Set static mesh properties
    if (Params->HasField(TEXT("static_mesh")))
    {
        FString MeshPath = Params->GetStringField(TEXT("static_mesh"));
        UStaticMesh* Mesh = Cast<UStaticMesh>(UEditorAssetLibrary::LoadAsset(MeshPath));
        if (Mesh)
        {
            MeshComponent->SetStaticMesh(Mesh);
        }
    }

    if (Params->HasField(TEXT("material")))
    {
        FString MaterialPath = Params->GetStringField(TEXT("material"));
        UMaterialInterface* Material = Cast<UMaterialInterface>(UEditorAssetLibrary::LoadAsset(MaterialPath));
        if (Material)
        {
            MeshComponent->SetMaterial(0, Material);
        }
    }

    // Mark the blueprint as modified
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("component"), ComponentName);
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleSetPawnProperties(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    // Find the blueprint
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Get the default object
    UObject* DefaultObject = Blueprint->GeneratedClass->GetDefaultObject();
    if (!DefaultObject)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get default object"));
    }

    // Track if any properties were set successfully
    bool bAnyPropertiesSet = false;
    TSharedPtr<FJsonObject> ResultsObj = MakeShared<FJsonObject>();
    
    // Set auto possess player if specified
    if (Params->HasField(TEXT("auto_possess_player")))
    {
        TSharedPtr<FJsonValue> AutoPossessValue = Params->Values.FindRef(TEXT("auto_possess_player"));
        
        FString ErrorMessage;
        if (FUnrealMCPCommonUtils::SetObjectProperty(DefaultObject, TEXT("AutoPossessPlayer"), AutoPossessValue, ErrorMessage))
        {
            bAnyPropertiesSet = true;
            TSharedPtr<FJsonObject> PropResultObj = MakeShared<FJsonObject>();
            PropResultObj->SetBoolField(TEXT("success"), true);
            ResultsObj->SetObjectField(TEXT("AutoPossessPlayer"), PropResultObj);
        }
        else
        {
            TSharedPtr<FJsonObject> PropResultObj = MakeShared<FJsonObject>();
            PropResultObj->SetBoolField(TEXT("success"), false);
            PropResultObj->SetStringField(TEXT("error"), ErrorMessage);
            ResultsObj->SetObjectField(TEXT("AutoPossessPlayer"), PropResultObj);
        }
    }
    
    // Set controller rotation properties
    const TCHAR* RotationProps[] = {
        TEXT("bUseControllerRotationYaw"),
        TEXT("bUseControllerRotationPitch"),
        TEXT("bUseControllerRotationRoll")
    };
    
    const TCHAR* ParamNames[] = {
        TEXT("use_controller_rotation_yaw"),
        TEXT("use_controller_rotation_pitch"),
        TEXT("use_controller_rotation_roll")
    };
    
    for (int32 i = 0; i < 3; i++)
    {
        if (Params->HasField(ParamNames[i]))
        {
            TSharedPtr<FJsonValue> Value = Params->Values.FindRef(ParamNames[i]);
            
            FString ErrorMessage;
            if (FUnrealMCPCommonUtils::SetObjectProperty(DefaultObject, RotationProps[i], Value, ErrorMessage))
            {
                bAnyPropertiesSet = true;
                TSharedPtr<FJsonObject> PropResultObj = MakeShared<FJsonObject>();
                PropResultObj->SetBoolField(TEXT("success"), true);
                ResultsObj->SetObjectField(RotationProps[i], PropResultObj);
            }
            else
            {
                TSharedPtr<FJsonObject> PropResultObj = MakeShared<FJsonObject>();
                PropResultObj->SetBoolField(TEXT("success"), false);
                PropResultObj->SetStringField(TEXT("error"), ErrorMessage);
                ResultsObj->SetObjectField(RotationProps[i], PropResultObj);
            }
        }
    }
    
    // Set can be damaged property
    if (Params->HasField(TEXT("can_be_damaged")))
    {
        TSharedPtr<FJsonValue> Value = Params->Values.FindRef(TEXT("can_be_damaged"));
        
        FString ErrorMessage;
        if (FUnrealMCPCommonUtils::SetObjectProperty(DefaultObject, TEXT("bCanBeDamaged"), Value, ErrorMessage))
        {
            bAnyPropertiesSet = true;
            TSharedPtr<FJsonObject> PropResultObj = MakeShared<FJsonObject>();
            PropResultObj->SetBoolField(TEXT("success"), true);
            ResultsObj->SetObjectField(TEXT("bCanBeDamaged"), PropResultObj);
        }
        else
        {
            TSharedPtr<FJsonObject> PropResultObj = MakeShared<FJsonObject>();
            PropResultObj->SetBoolField(TEXT("success"), false);
            PropResultObj->SetStringField(TEXT("error"), ErrorMessage);
            ResultsObj->SetObjectField(TEXT("bCanBeDamaged"), PropResultObj);
        }
    }

    // Mark the blueprint as modified if any properties were set
    if (bAnyPropertiesSet)
    {
        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    }
    else if (ResultsObj->Values.Num() == 0)
    {
        // No properties were specified
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("No properties specified to set"));
    }

    TSharedPtr<FJsonObject> ResponseObj = MakeShared<FJsonObject>();
    ResponseObj->SetStringField(TEXT("blueprint"), BlueprintName);
    ResponseObj->SetBoolField(TEXT("success"), bAnyPropertiesSet);
    ResponseObj->SetObjectField(TEXT("results"), ResultsObj);
    return ResponseObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleGetBlueprintComponents(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    // Find the blueprint (supports full /Game/... paths and short names)
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    TArray<TSharedPtr<FJsonValue>> ComponentsArray;

    if (Blueprint->SimpleConstructionScript)
    {
        for (USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
        {
            if (!Node)
            {
                continue;
            }

            TSharedPtr<FJsonObject> ComponentObj = MakeShared<FJsonObject>();
            ComponentObj->SetStringField(TEXT("name"), Node->GetVariableName().ToString());
            ComponentObj->SetStringField(TEXT("class"), Node->ComponentClass ? Node->ComponentClass->GetName() : TEXT("Unknown"));

            ComponentsArray.Add(MakeShared<FJsonValueObject>(ComponentObj));
        }
    }

    // Also report components inherited from a native/parent class default object,
    // since SimpleConstructionScript only lists components added in THIS blueprint.
    TArray<TSharedPtr<FJsonValue>> InheritedComponentsArray;
    if (Blueprint->GeneratedClass)
    {
        if (UObject* DefaultObject = Blueprint->GeneratedClass->GetDefaultObject())
        {
            TArray<UActorComponent*> InheritedComponents;
            if (AActor* DefaultActor = Cast<AActor>(DefaultObject))
            {
                DefaultActor->GetComponents(InheritedComponents);
            }

            for (UActorComponent* Component : InheritedComponents)
            {
                if (!Component)
                {
                    continue;
                }
                TSharedPtr<FJsonObject> ComponentObj = MakeShared<FJsonObject>();
                ComponentObj->SetStringField(TEXT("name"), Component->GetName());
                ComponentObj->SetStringField(TEXT("class"), Component->GetClass()->GetName());
                InheritedComponentsArray.Add(MakeShared<FJsonValueObject>(ComponentObj));
            }
        }
    }

    TSharedPtr<FJsonObject> ResponseObj = MakeShared<FJsonObject>();
    ResponseObj->SetStringField(TEXT("blueprint"), BlueprintName);
    ResponseObj->SetArrayField(TEXT("components"), ComponentsArray);
    ResponseObj->SetArrayField(TEXT("all_components_on_default_object"), InheritedComponentsArray);
    return ResponseObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleGetBlueprintVariables(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    // Find the blueprint (supports full /Game/... paths and short names)
    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    // Token economy: inherited variables (every CPF_Edit property from every
    // native/Blueprint base class) are almost always noise - opt in explicitly.
    bool bIncludeInherited = false;
    Params->TryGetBoolField(TEXT("include_inherited"), bIncludeInherited);
    FString NameFilter;
    Params->TryGetStringField(TEXT("name_filter"), NameFilter);

    TSet<FName> OwnVariableNames;
    TArray<TSharedPtr<FJsonValue>> VariablesArray;

    for (const FBPVariableDescription& VarDesc : Blueprint->NewVariables)
    {
        OwnVariableNames.Add(VarDesc.VarName);
        if (!NameFilter.IsEmpty() && !VarDesc.VarName.ToString().Contains(NameFilter))
        {
            continue;
        }

        TSharedPtr<FJsonObject> VarObj = MakeShared<FJsonObject>();
        VarObj->SetStringField(TEXT("name"), VarDesc.VarName.ToString());
        VarObj->SetStringField(TEXT("category"), VarDesc.VarType.PinCategory.ToString());

        if (VarDesc.VarType.PinSubCategoryObject.IsValid())
        {
            VarObj->SetStringField(TEXT("sub_type"), VarDesc.VarType.PinSubCategoryObject->GetName());
        }
        else if (!VarDesc.VarType.PinSubCategory.IsNone())
        {
            VarObj->SetStringField(TEXT("sub_type"), VarDesc.VarType.PinSubCategory.ToString());
        }

        VarObj->SetBoolField(TEXT("is_array"), VarDesc.VarType.ContainerType == EPinContainerType::Array);
        VarObj->SetBoolField(TEXT("is_set"), VarDesc.VarType.ContainerType == EPinContainerType::Set);
        VarObj->SetBoolField(TEXT("is_map"), VarDesc.VarType.ContainerType == EPinContainerType::Map);
        VarObj->SetBoolField(TEXT("is_exposed_to_editor"), (VarDesc.PropertyFlags & CPF_Edit) != 0);
        VarObj->SetStringField(TEXT("category_grouping"), VarDesc.Category.ToString());

        VariablesArray.Add(MakeShared<FJsonValueObject>(VarObj));
    }

    TArray<TSharedPtr<FJsonValue>> InheritedVariablesArray;
    if (bIncludeInherited && Blueprint->GeneratedClass)
    {
        for (TFieldIterator<FProperty> PropIt(Blueprint->GeneratedClass); PropIt; ++PropIt)
        {
            FProperty* Property = *PropIt;
            if (!Property || !Property->HasAnyPropertyFlags(CPF_Edit) || OwnVariableNames.Contains(Property->GetFName()))
            {
                continue;
            }
            if (!NameFilter.IsEmpty() && !Property->GetName().Contains(NameFilter))
            {
                continue;
            }

            TSharedPtr<FJsonObject> VarObj = MakeShared<FJsonObject>();
            VarObj->SetStringField(TEXT("name"), Property->GetName());
            VarObj->SetStringField(TEXT("type"), Property->GetCPPType());
            VarObj->SetStringField(TEXT("declared_in"), Property->GetOwnerClass() ? Property->GetOwnerClass()->GetName() : TEXT("Unknown"));
            InheritedVariablesArray.Add(MakeShared<FJsonValueObject>(VarObj));
        }
    }

    TSharedPtr<FJsonObject> ResponseObj = MakeShared<FJsonObject>();
    ResponseObj->SetStringField(TEXT("blueprint"), BlueprintName);
    ResponseObj->SetArrayField(TEXT("variables"), VariablesArray);
    if (bIncludeInherited)
    {
        ResponseObj->SetArrayField(TEXT("inherited_variables"), InheritedVariablesArray);
    }
    return ResponseObj;
}

namespace
{
    // Shared by HandleGetDataAssetProperties / HandleSetDataAssetProperties.
    // Accepts a short name (resolved under /Game/ then via a project-wide
    // AssetRegistry search by leaf name, same as FindBlueprintByName) or a
    // full content path.
    UObject* ResolveDataAssetByPathOrName(const FString& AssetPath)
    {
        UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
        if (!Asset && !AssetPath.StartsWith(TEXT("/")))
        {
            FString Prefixed = TEXT("/Game/") + AssetPath;
            Asset = LoadObject<UObject>(nullptr, *Prefixed);
        }
        if (!Asset)
        {
            // Falls back to a project-wide search by leaf name across all asset
            // classes (not just Blueprint), so this also finds e.g. Data Assets
            // by short name.
            FString LeafName = AssetPath;
            int32 LastSlash;
            if (LeafName.FindLastChar(TEXT('/'), LastSlash))
            {
                LeafName = LeafName.Mid(LastSlash + 1);
            }

            FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
            TArray<FAssetData> AssetDataList;
            AssetRegistryModule.Get().GetAssetsByPackageName(*FString::Printf(TEXT("/Game/%s"), *LeafName), AssetDataList);
            if (AssetDataList.Num() == 0)
            {
                // Brute-force fallback: scan everything under /Game and match by leaf name.
                AssetRegistryModule.Get().GetAssetsByPath(FName(TEXT("/Game")), AssetDataList, true);
            }
            for (const FAssetData& AssetData : AssetDataList)
            {
                if (AssetData.AssetName.ToString().Equals(LeafName, ESearchCase::IgnoreCase))
                {
                    Asset = AssetData.GetAsset();
                    break;
                }
            }
        }
        return Asset;
    }
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleGetDataAssetProperties(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString AssetPath;
    if (!Params->TryGetStringField(TEXT("asset_path"), AssetPath))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'asset_path' parameter"));
    }

    // Generic read-only inspector for any UObject-derived asset (Data Assets,
    // structs-as-assets, Blueprints, etc.).
    UObject* Asset = ResolveDataAssetByPathOrName(AssetPath);

    if (!Asset)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Asset not found: %s"), *AssetPath));
    }

    // DataTables keep their rows in RowMap (not an editable UPROPERTY), so the
    // generic property walk below can't see them - export them as JSON here.
    // This is what makes item tables like AGIS's DT_Items readable over MCP.
    // Token economy: optional row_names restricts this to a subset of rows -
    // GetTableAsJSON has no native row filter, so the full table is exported
    // once and then filtered by each row's "Name" field (UE's DataTable JSON
    // export is an array of {"Name": <row name>, ...fields} objects).
    FString DataTableRowsJson;
    if (UDataTable* AsDataTable = Cast<UDataTable>(Asset))
    {
        DataTableRowsJson = AsDataTable->GetTableAsJSON(EDataTableExportFlags::UseJsonObjectsForStructs);

        const TArray<TSharedPtr<FJsonValue>>* RowNamesJsonArray = nullptr;
        if (Params->TryGetArrayField(TEXT("row_names"), RowNamesJsonArray) && RowNamesJsonArray->Num() > 0)
        {
            TArray<FString> RowNamesFilter;
            for (const TSharedPtr<FJsonValue>& V : *RowNamesJsonArray)
            {
                RowNamesFilter.Add(V->AsString());
            }

            TArray<TSharedPtr<FJsonValue>> AllRows;
            TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(DataTableRowsJson);
            if (FJsonSerializer::Deserialize(Reader, AllRows))
            {
                TArray<TSharedPtr<FJsonValue>> FilteredRows;
                for (const TSharedPtr<FJsonValue>& RowVal : AllRows)
                {
                    const TSharedPtr<FJsonObject>* RowObj;
                    FString RowName;
                    if (RowVal->TryGetObject(RowObj) && (*RowObj)->TryGetStringField(TEXT("Name"), RowName) && RowNamesFilter.Contains(RowName))
                    {
                        FilteredRows.Add(RowVal);
                    }
                }
                FString FilteredJson;
                TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&FilteredJson);
                FJsonSerializer::Serialize(FilteredRows, Writer);
                DataTableRowsJson = FilteredJson;
            }
        }
    }

    // Widget Blueprints additionally expose their designer hierarchy: the
    // WidgetTree lives on the UWidgetBlueprint editor asset (not the CDO), so
    // capture it here before the CDO substitution below. This is the only MCP
    // way to see how a UMG layout is structured (e.g. which container widgets
    // an AGIS inventory panel actually contains) without opening the editor.
    // Token economy: optional max_widget_depth caps recursion for large
    // hierarchies - unlimited (full tree) by default.
    TSharedPtr<FJsonObject> WidgetTreeJson;
    if (UWidgetBlueprint* AsWidgetBP = Cast<UWidgetBlueprint>(Asset))
    {
        if (AsWidgetBP->WidgetTree && AsWidgetBP->WidgetTree->RootWidget)
        {
            int32 MaxDepth = -1;
            double MaxDepthD;
            if (Params->TryGetNumberField(TEXT("max_widget_depth"), MaxDepthD))
            {
                MaxDepth = FMath::Max(0, (int32)MaxDepthD);
            }

            TFunction<TSharedPtr<FJsonObject>(UWidget*, int32)> ExportWidget =
                [&ExportWidget, MaxDepth](UWidget* Widget, int32 Depth) -> TSharedPtr<FJsonObject>
            {
                TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
                Obj->SetStringField(TEXT("name"), Widget->GetName());
                Obj->SetStringField(TEXT("class"), Widget->GetClass()->GetName());
                Obj->SetBoolField(TEXT("is_variable"), Widget->bIsVariable);
                if (UPanelWidget* Panel = Cast<UPanelWidget>(Widget))
                {
                    if (MaxDepth < 0 || Depth < MaxDepth)
                    {
                        TArray<TSharedPtr<FJsonValue>> Children;
                        for (int32 ChildIdx = 0; ChildIdx < Panel->GetChildrenCount(); ++ChildIdx)
                        {
                            if (UWidget* Child = Panel->GetChildAt(ChildIdx))
                            {
                                Children.Add(MakeShared<FJsonValueObject>(ExportWidget(Child, Depth + 1)));
                            }
                        }
                        Obj->SetArrayField(TEXT("children"), Children);
                    }
                    else
                    {
                        Obj->SetNumberField(TEXT("truncated_children_count"), Panel->GetChildrenCount());
                    }
                }
                return Obj;
            };
            WidgetTreeJson = ExportWidget(AsWidgetBP->WidgetTree->RootWidget, 0);
        }
    }

    // If this is a Blueprint asset, the gameplay-relevant properties (e.g.
    // DefaultPawnClass) live on its generated class's default object, not on
    // the UBlueprint editor asset itself - switch to that.
    if (UBlueprint* AsBlueprint = Cast<UBlueprint>(Asset))
    {
        if (AsBlueprint->GeneratedClass)
        {
            if (UObject* CDO = AsBlueprint->GeneratedClass->GetDefaultObject())
            {
                Asset = CDO;
            }
        }
    }

    TArray<TSharedPtr<FJsonValue>> PropertiesArray;

    for (TFieldIterator<FProperty> PropIt(Asset->GetClass()); PropIt; ++PropIt)
    {
        FProperty* Property = *PropIt;
        if (!Property || !Property->HasAnyPropertyFlags(CPF_Edit))
        {
            continue;
        }

        FString ValueString;
        Property->ExportText_InContainer(0, ValueString, Asset, Asset, Asset, PPF_None);

        TSharedPtr<FJsonObject> PropObj = MakeShared<FJsonObject>();
        PropObj->SetStringField(TEXT("name"), Property->GetName());
        PropObj->SetStringField(TEXT("type"), Property->GetCPPType());
        PropObj->SetStringField(TEXT("value"), ValueString);
        PropertiesArray.Add(MakeShared<FJsonValueObject>(PropObj));
    }

    TSharedPtr<FJsonObject> ResponseObj = MakeShared<FJsonObject>();
    ResponseObj->SetStringField(TEXT("asset"), AssetPath);
    ResponseObj->SetStringField(TEXT("class"), Asset->GetClass()->GetName());
    ResponseObj->SetArrayField(TEXT("properties"), PropertiesArray);
    if (WidgetTreeJson.IsValid())
    {
        ResponseObj->SetObjectField(TEXT("widget_tree"), WidgetTreeJson);
    }
    if (!DataTableRowsJson.IsEmpty())
    {
        ResponseObj->SetStringField(TEXT("rows_json"), DataTableRowsJson);
    }
    return ResponseObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleSetDataAssetProperties(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString AssetPath;
    if (!Params->TryGetStringField(TEXT("asset_path"), AssetPath))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'asset_path' parameter"));
    }

    FString PropertyName;
    if (!Params->TryGetStringField(TEXT("property_name"), PropertyName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'property_name' parameter"));
    }

    FString PropertyValue;
    if (!Params->TryGetStringField(TEXT("property_value"), PropertyValue))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'property_value' parameter"));
    }

    // Generic writer counterpart to HandleGetDataAssetProperties: takes the same
    // ExportText-style string format that the getter returns (so a round-trip
    // get -> tweak -> set works even for complex nested struct arrays like
    // Containers, which a per-type JSON setter can't handle generically) and
    // parses it back with ImportText.
    UObject* Asset = ResolveDataAssetByPathOrName(AssetPath);
    if (!Asset)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Asset not found: %s"), *AssetPath));
    }

    // When this is a Blueprint, the property lives on the generated class's
    // CDO, but the CDO isn't itself the thing SaveLoadedAsset/MarkPackageDirty
    // should be called on for a reliable disk save - keep a separate handle
    // to the Blueprint asset (what actually owns the package) for that.
    UObject* ObjectToSave = Asset;
    if (UBlueprint* AsBlueprint = Cast<UBlueprint>(Asset))
    {
        if (AsBlueprint->GeneratedClass)
        {
            if (UObject* CDO = AsBlueprint->GeneratedClass->GetDefaultObject())
            {
                Asset = CDO;
            }
        }
    }

    FProperty* Property = Asset->GetClass()->FindPropertyByName(*PropertyName);
    if (!Property)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Property not found: %s"), *PropertyName));
    }

    Asset->Modify();

    const TCHAR* ImportResult = Property->ImportText_InContainer(*PropertyValue, Asset, Asset, PPF_None);
    if (!ImportResult)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(
            FString::Printf(TEXT("Failed to parse value for property '%s': %s"), *PropertyName, *PropertyValue));
    }

    if (UBlueprint* AsBlueprint = Cast<UBlueprint>(ObjectToSave))
    {
        FBlueprintEditorUtils::MarkBlueprintAsModified(AsBlueprint);
    }

    ObjectToSave->MarkPackageDirty();
    bool bSaved = UEditorAssetLibrary::SaveLoadedAsset(ObjectToSave, false);

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("asset"), AssetPath);
    ResultObj->SetStringField(TEXT("property"), PropertyName);
    ResultObj->SetBoolField(TEXT("success"), true);
    ResultObj->SetBoolField(TEXT("saved"), bSaved);
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleDuplicateAsset(const TSharedPtr<FJsonObject>& Params)
{
    FString SourcePath;
    if (!Params->TryGetStringField(TEXT("source_asset_path"), SourcePath))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'source_asset_path' parameter"));
    }

    FString DestPath;
    if (!Params->TryGetStringField(TEXT("destination_asset_path"), DestPath))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'destination_asset_path' parameter"));
    }

    UObject* SourceAsset = ResolveDataAssetByPathOrName(SourcePath);
    if (!SourceAsset)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Source asset not found: %s"), *SourcePath));
    }

    if (!DestPath.StartsWith(TEXT("/")))
    {
        DestPath = TEXT("/Game/") + DestPath;
    }

    FString SourcePackagePath = SourceAsset->GetOutermost()->GetName();
    UObject* NewAsset = UEditorAssetLibrary::DuplicateAsset(SourcePackagePath, DestPath);
    if (!NewAsset)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(
            FString::Printf(TEXT("Failed to duplicate asset from %s to %s"), *SourcePackagePath, *DestPath));
    }

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("source"), SourcePackagePath);
    ResultObj->SetStringField(TEXT("destination"), DestPath);
    ResultObj->SetBoolField(TEXT("success"), true);
    return ResultObj;
}

TSharedPtr<FJsonObject> FUnrealMCPBlueprintCommands::HandleListBlueprintFunctions(const TSharedPtr<FJsonObject>& Params)
{
    FString BlueprintName;
    if (!Params->TryGetStringField(TEXT("blueprint_name"), BlueprintName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'blueprint_name' parameter"));
    }

    UBlueprint* Blueprint = FUnrealMCPCommonUtils::FindBlueprint(BlueprintName);
    if (!Blueprint || !Blueprint->GeneratedClass)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Blueprint not found: %s"), *BlueprintName));
    }

    UClass* Class = Blueprint->GeneratedClass;

    // Token economy: inherited functions (every UFunction from every
    // native/Blueprint base class - UObject/ActorComponent/... included) are
    // almost always noise for a class with any non-trivial inheritance depth -
    // opt in explicitly.
    bool bIncludeInherited = false;
    Params->TryGetBoolField(TEXT("include_inherited"), bIncludeInherited);
    FString NameFilter;
    Params->TryGetStringField(TEXT("name_filter"), NameFilter);

    TArray<TSharedPtr<FJsonValue>> FunctionsArray;
    TArray<TSharedPtr<FJsonValue>> InheritedFunctionsArray;

    for (TFieldIterator<UFunction> FuncIt(Class); FuncIt; ++FuncIt)
    {
        UFunction* Function = *FuncIt;
        if (!Function || (!NameFilter.IsEmpty() && !Function->GetName().Contains(NameFilter)))
        {
            continue;
        }

        UClass* OwnerClass = Function->GetOwnerClass();
        const bool bIsInherited = OwnerClass != Class;
        if (bIsInherited && !bIncludeInherited)
        {
            continue;
        }

        TSharedPtr<FJsonObject> FuncObj = MakeShared<FJsonObject>();
        FuncObj->SetStringField(TEXT("name"), Function->GetName());
        FuncObj->SetBoolField(TEXT("is_pure"), Function->HasAnyFunctionFlags(FUNC_BlueprintPure));
        FuncObj->SetBoolField(TEXT("is_blueprint_callable"), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));

        TArray<TSharedPtr<FJsonValue>> ParamsArray;
        FString ReturnType;
        for (TFieldIterator<FProperty> PropIt(Function); PropIt; ++PropIt)
        {
            FProperty* Param = *PropIt;
            if (!Param->HasAnyPropertyFlags(CPF_Parm))
            {
                continue;
            }
            if (Param->HasAnyPropertyFlags(CPF_ReturnParm))
            {
                ReturnType = Param->GetCPPType();
                continue;
            }

            TSharedPtr<FJsonObject> ParamObj = MakeShared<FJsonObject>();
            ParamObj->SetStringField(TEXT("name"), Param->GetName());
            ParamObj->SetStringField(TEXT("type"), Param->GetCPPType());
            ParamObj->SetBoolField(TEXT("is_out"), Param->HasAnyPropertyFlags(CPF_OutParm) && !Param->HasAnyPropertyFlags(CPF_ConstParm));
            ParamsArray.Add(MakeShared<FJsonValueObject>(ParamObj));
        }
        FuncObj->SetArrayField(TEXT("params"), ParamsArray);
        FuncObj->SetStringField(TEXT("return_type"), ReturnType);

        if (bIsInherited)
        {
            FuncObj->SetStringField(TEXT("declared_in"), OwnerClass ? OwnerClass->GetName() : TEXT("Unknown"));
            InheritedFunctionsArray.Add(MakeShared<FJsonValueObject>(FuncObj));
        }
        else
        {
            FunctionsArray.Add(MakeShared<FJsonValueObject>(FuncObj));
        }
    }

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("blueprint"), BlueprintName);
    ResultObj->SetArrayField(TEXT("functions"), FunctionsArray);
    if (bIncludeInherited)
    {
        ResultObj->SetArrayField(TEXT("inherited_functions"), InheritedFunctionsArray);
    }
    return ResultObj;
}
