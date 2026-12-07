#include "Commands/UnrealMCPAuthoringCommands.h"
#include "Commands/UnrealMCPCommonUtils.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "Factories/AnimBlueprintFactory.h"
#include "AnimationGraphSchema.h"
#include "AnimGraphNode_PoseSnapshot.h"
#include "AnimGraphNode_TwoWayBlend.h"
#include "AnimGraphNode_BlendListByBool.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallArrayFunction.h"
#include "K2Node_MakeArray.h"
#include "K2Node_GetArrayItem.h"
#include "K2Node_MakeStruct.h"
#include "K2Node_BreakStruct.h"
#include "K2Node_Select.h"
#include "K2Node_Knot.h"
#include "K2Node_Self.h"
#include "K2Node_DynamicCast.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/StructureEditorUtils.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorAssetLibrary.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"
#include "ScopedTransaction.h"

namespace MCPAuthoring
{
using FJson = TSharedPtr<FJsonObject>;
FJson AuthoringError(const FString& Message) { return FUnrealMCPCommonUtils::CreateErrorResponse(Message); }
FString Str(const FJson& P, const TCHAR* Key) { FString V; P->TryGetStringField(Key, V); return V; }
bool Flag(const FJson& P, const TCHAR* Key) { bool V = false; P->TryGetBoolField(Key, V); return V; }
FJson Success() { auto R = MakeShared<FJsonObject>(); R->SetBoolField(TEXT("success"), true); return R; }

bool Identifier(const FString& Name)
{
    if (Name.IsEmpty() || !(FChar::IsAlpha(Name[0]) || Name[0] == TEXT('_'))) return false;
    for (TCHAR C : Name) if (!(FChar::IsAlnum(C) || C == TEXT('_'))) return false;
    return true;
}

bool UniqueName(UBlueprint* BP, const FString& Name)
{
    FKismetNameValidator Validator(BP);
    return Validator.IsValid(Name) == EValidatorResult::Ok;
}

bool PinType(const FJson& P, FEdGraphPinType& Out, FString& Why)
{
    const FString Type = Str(P, TEXT("category")).ToLower();
    const FString Path = Str(P, TEXT("type_path"));
    if (Type == TEXT("bool") || Type == TEXT("boolean")) Out.PinCategory = UEdGraphSchema_K2::PC_Boolean;
    else if (Type == TEXT("int") || Type == TEXT("integer")) Out.PinCategory = UEdGraphSchema_K2::PC_Int;
    else if (Type == TEXT("int64")) Out.PinCategory = UEdGraphSchema_K2::PC_Int64;
    else if (Type == TEXT("byte")) Out.PinCategory = UEdGraphSchema_K2::PC_Byte;
    else if (Type == TEXT("float") || Type == TEXT("double"))
    {
        Out.PinCategory = UEdGraphSchema_K2::PC_Real;
        Out.PinSubCategory = Type == TEXT("float") ? UEdGraphSchema_K2::PC_Float : UEdGraphSchema_K2::PC_Double;
    }
    else if (Type == TEXT("string")) Out.PinCategory = UEdGraphSchema_K2::PC_String;
    else if (Type == TEXT("name")) Out.PinCategory = UEdGraphSchema_K2::PC_Name;
    else if (Type == TEXT("text")) Out.PinCategory = UEdGraphSchema_K2::PC_Text;
    else if (Type == TEXT("object") || Type == TEXT("class"))
    {
        UClass* Class = LoadClass<UObject>(nullptr, *Path);
        if (!Class || !UEdGraphSchema_K2::IsAllowableBlueprintVariableType(Class)) { Why = TEXT("type_path must resolve to a Blueprint-usable UObject class"); return false; }
        Out.PinCategory = Type == TEXT("object") ? UEdGraphSchema_K2::PC_Object : UEdGraphSchema_K2::PC_Class;
        Out.PinSubCategoryObject = Class;
    }
    else
    {
        FString StructPath = Path;
        if (Type == TEXT("vector")) StructPath = TEXT("/Script/CoreUObject.Vector");
        else if (Type == TEXT("rotator")) StructPath = TEXT("/Script/CoreUObject.Rotator");
        else if (Type == TEXT("transform")) StructPath = TEXT("/Script/CoreUObject.Transform");
        else if (Type == TEXT("linearcolor")) StructPath = TEXT("/Script/CoreUObject.LinearColor");
        else if (Type != TEXT("struct")) { Why = TEXT("Unsupported pin category: ") + Type; return false; }
        UScriptStruct* Struct = LoadObject<UScriptStruct>(nullptr, *StructPath);
        if (!Struct || !UEdGraphSchema_K2::IsAllowableBlueprintVariableType(Struct)) { Why = TEXT("Struct type_path must resolve to a Blueprint-usable struct: ") + StructPath; return false; }
        Out.PinCategory = UEdGraphSchema_K2::PC_Struct;
        Out.PinSubCategoryObject = Struct;
    }
    Out.ContainerType = Flag(P, TEXT("array")) ? EPinContainerType::Array : EPinContainerType::None;
    return true;
}

FJson TypeJson(const FEdGraphPinType& Type)
{
    auto R = MakeShared<FJsonObject>();
    R->SetStringField(TEXT("category"), Type.PinCategory.ToString());
    R->SetStringField(TEXT("subcategory"), Type.PinSubCategory.ToString());
    R->SetStringField(TEXT("type_path"), Type.PinSubCategoryObject.IsValid() ? Type.PinSubCategoryObject->GetPathName() : TEXT(""));
    R->SetBoolField(TEXT("array"), Type.IsArray());
    return R;
}

TArray<UEdGraph*> Graphs(UBlueprint* BP)
{
    TArray<UEdGraph*> Result;
    BP->GetAllGraphs(Result);
    return Result;
}
UEdGraph* Graph(UBlueprint* BP, const FString& Name)
{
    UEdGraph* Found = nullptr;
    for (UEdGraph* G : Graphs(BP))
        if (G && (G->GetName() == Name || G->GetPathName() == Name))
        { if (Found && Found != G) return nullptr; Found = G; }
    return Found;
}
UEdGraphNode* Node(UEdGraph* G, const FString& Id)
{
    FGuid Guid;
    if (!FGuid::Parse(Id, Guid)) return nullptr;
    for (UEdGraphNode* N : G->Nodes) if (N && N->NodeGuid == Guid) return N;
    return nullptr;
}
FJson NodeJson(UEdGraphNode* N)
{
    auto R = FUnrealMCPCommonUtils::NodeToJson(N, N->GetGraph()->GetName(), true);
    R->SetStringField(TEXT("node_id"), N->NodeGuid.ToString());
    R->SetStringField(TEXT("node_class"), N->GetClass()->GetPathName());
    TArray<TSharedPtr<FJsonValue>> Pins;
    for (UEdGraphPin* Pin : N->Pins)
    {
        auto P = TypeJson(Pin->PinType);
        P->SetStringField(TEXT("name"), Pin->PinName.ToString());
        P->SetStringField(TEXT("direction"), Pin->Direction == EGPD_Input ? TEXT("input") : TEXT("output"));
        P->SetBoolField(TEXT("hidden"), Pin->bHidden);
        Pins.Add(MakeShared<FJsonValueObject>(P));
    }
    R->SetArrayField(TEXT("pin_types"), Pins);
    return R;
}
FJson Dump(UBlueprint* BP)
{
    auto R = Success();
    R->SetStringField(TEXT("asset_path"), BP->GetPathName());
    R->SetStringField(TEXT("asset_class"), BP->GetClass()->GetPathName());
    R->SetStringField(TEXT("parent_class"), BP->ParentClass ? BP->ParentClass->GetPathName() : TEXT(""));
    if (UAnimBlueprint* ABP = Cast<UAnimBlueprint>(BP)) R->SetStringField(TEXT("target_skeleton"), GetPathNameSafe(ABP->TargetSkeleton));
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (UEdGraph* G : Graphs(BP))
    {
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), G->GetName());
        Row->SetStringField(TEXT("path"), G->GetPathName());
        Row->SetStringField(TEXT("schema"), G->GetSchema()->GetClass()->GetPathName());
        TArray<TSharedPtr<FJsonValue>> Nodes;
        for (UEdGraphNode* N : G->Nodes) if (N) Nodes.Add(MakeShared<FJsonValueObject>(NodeJson(N)));
        Row->SetArrayField(TEXT("nodes"), Nodes);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    R->SetArrayField(TEXT("graphs"), Rows);
    return R;
}

bool NewPath(const FString& Path, FString& Why)
{
    if (!Path.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(Path) || !Identifier(FPackageName::GetLongPackageAssetName(Path)))
    { Why = TEXT("asset_path must be a valid /Game/Folder/Asset package path"); return false; }
    if (UEditorAssetLibrary::DoesAssetExist(Path) || FindPackage(nullptr, *Path))
    { Why = TEXT("Asset/package already exists: ") + Path; return false; }
    return true;
}

FJson StructDump(UUserDefinedStruct* S)
{
    auto R = Success();
    R->SetStringField(TEXT("asset_class"), S->GetClass()->GetPathName());
    R->SetStringField(TEXT("path"), S->GetPathName());
    R->SetNumberField(TEXT("status"), static_cast<int32>(S->Status));
    TArray<TSharedPtr<FJsonValue>> Members;
    for (const FStructVariableDescription& V : FStructureEditorUtils::GetVarDesc(S))
    {
        auto M = TypeJson(V.ToPinType());
        M->SetStringField(TEXT("guid"), V.VarGuid.ToString());
        M->SetStringField(TEXT("name"), V.FriendlyName);
        M->SetStringField(TEXT("internal_name"), V.VarName.ToString());
        M->SetStringField(TEXT("default_value"), V.DefaultValue);
        Members.Add(MakeShared<FJsonValueObject>(M));
    }
    R->SetArrayField(TEXT("members"), Members);
    return R;
}

FJson AddNode(UBlueprint* BP, UEdGraph* G, const FJson& P)
{
    const FString Kind = Str(P, TEXT("kind"));
    UEdGraphNode* N = nullptr;
    // Deliberate allowlist: arbitrary UObject construction is not graph authoring.
    if (Kind == TEXT("branch")) N = NewObject<UK2Node_IfThenElse>(G);
    else if (Kind == TEXT("sequence")) N = NewObject<UK2Node_ExecutionSequence>(G);
    else if (Kind == TEXT("select")) N = NewObject<UK2Node_Select>(G);
    else if (Kind == TEXT("reroute")) N = NewObject<UK2Node_Knot>(G);
    else if (Kind == TEXT("self")) N = NewObject<UK2Node_Self>(G);
    else if (Kind == TEXT("make_array")) N = NewObject<UK2Node_MakeArray>(G);
    else if (Kind == TEXT("array_get")) N = NewObject<UK2Node_GetArrayItem>(G);
    else if (Kind == TEXT("function_result"))
    {
        if (!BP->FunctionGraphs.Contains(G)) return AuthoringError(TEXT("Function result requires a function graph"));
        auto R = NewObject<UK2Node_FunctionResult>(G);
        R->FunctionReference.SetSelfMember(G->GetFName()); N = R;
    }
    else if (Kind == TEXT("custom_event"))
    {
        const FString Name = Str(P, TEXT("name"));
        if (!BP->UbergraphPages.Contains(G) || !Identifier(Name) || !UniqueName(BP, Name))
            return AuthoringError(TEXT("Custom event requires an ubergraph and a unique identifier"));
        auto E = NewObject<UK2Node_CustomEvent>(G); E->CustomFunctionName = FName(*Name); N = E;
    }
    else if (Kind == TEXT("variable_get") || Kind == TEXT("variable_set"))
    {
        const FName Name(*Str(P, TEXT("name")));
        UClass* Owner = BP->SkeletonGeneratedClass ? BP->SkeletonGeneratedClass : BP->GeneratedClass;
        if (FBlueprintEditorUtils::FindNewVariableIndex(BP, Name) == INDEX_NONE && (!Owner || !FindFProperty<FProperty>(Owner, Name)))
            return AuthoringError(TEXT("Variable not found; add/compile it first"));
        UK2Node_Variable* V = Kind == TEXT("variable_get") ? static_cast<UK2Node_Variable*>(NewObject<UK2Node_VariableGet>(G)) : NewObject<UK2Node_VariableSet>(G);
        V->VariableReference.SetSelfMember(Name); N = V;
    }
    else if (Kind == TEXT("cast"))
    {
        UClass* Class = LoadClass<UObject>(nullptr, *Str(P, TEXT("class_path")));
        if (!Class) return AuthoringError(TEXT("cast class_path did not resolve"));
        auto C = NewObject<UK2Node_DynamicCast>(G); C->TargetType = Class; N = C;
    }
    else if (Kind == TEXT("call_function"))
    {
        const FString OwnerPath = Str(P, TEXT("owner_class"));
        UClass* Owner = OwnerPath == TEXT("self") ? BP->SkeletonGeneratedClass.Get() : LoadClass<UObject>(nullptr, *OwnerPath);
        UFunction* F = Owner ? Owner->FindFunctionByName(FName(*Str(P, TEXT("function")))) : nullptr;
        if (!F || !F->HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintPure)) return AuthoringError(TEXT("Requested function is missing or not Blueprint-callable"));
        UK2Node_CallFunction* C = F->HasMetaData(TEXT("ArrayParm")) ? NewObject<UK2Node_CallArrayFunction>(G) : NewObject<UK2Node_CallFunction>(G);
        C->SetFromFunction(F); N = C;
    }
    else if (Kind == TEXT("for_each_loop") || Kind == TEXT("for_loop") || Kind == TEXT("for_each_loop_with_break") || Kind == TEXT("for_loop_with_break"))
    {
        UBlueprint* Library = LoadObject<UBlueprint>(nullptr, TEXT("/Engine/EditorBlueprintResources/StandardMacros.StandardMacros"));
        const FString Name = Kind == TEXT("for_each_loop") ? TEXT("ForEachLoop") : Kind == TEXT("for_loop") ? TEXT("ForLoop") : Kind == TEXT("for_each_loop_with_break") ? TEXT("ForEachLoopWithBreak") : TEXT("ForLoopWithBreak");
        UEdGraph* Macro = Library ? Graph(Library, Name) : nullptr;
        if (!Macro) return AuthoringError(TEXT("Standard loop macro not found: ") + Name);
        auto M = NewObject<UK2Node_MacroInstance>(G); M->SetMacroGraph(Macro); N = M;
    }
    else if (Kind == TEXT("make_struct") || Kind == TEXT("break_struct"))
    {
        UScriptStruct* S = LoadObject<UScriptStruct>(nullptr, *Str(P, TEXT("struct_path")));
        if (!S) return AuthoringError(TEXT("struct_path did not resolve"));
        if (Kind == TEXT("make_struct"))
        {
            if (!UK2Node_MakeStruct::CanBeMade(S)) return AuthoringError(TEXT("Struct cannot use MakeStruct; use its native make function if provided"));
            auto M = NewObject<UK2Node_MakeStruct>(G); M->StructType = S; N = M;
        }
        else
        {
            // CanBeBroken is not exported from BlueprintGraph in UE 5.5.
            // Apply its public-type/native-break restrictions without linking private APIs.
            bool HasVisibleMember = false;
            for (TFieldIterator<FProperty> It(S); It; ++It)
            {
                FEdGraphPinType MemberType;
                HasVisibleMember |= It->HasAnyPropertyFlags(CPF_BlueprintVisible) && GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(*It, MemberType);
            }
            if (S->HasMetaData(TEXT("HasNativeBreak")) || !UEdGraphSchema_K2::IsAllowableBlueprintVariableType(S) || !HasVisibleMember)
                return AuthoringError(TEXT("Struct cannot use BreakStruct; use its native break function if provided"));
            auto B = NewObject<UK2Node_BreakStruct>(G); B->StructType = S; N = B;
        }
    }
    else if (Kind == TEXT("pose_snapshot") || Kind == TEXT("pose_blend") || Kind == TEXT("pose_select_bool"))
    {
        if (!Cast<UAnimBlueprint>(BP) || !Cast<UAnimationGraphSchema>(G->GetSchema())) return AuthoringError(TEXT("Pose nodes require an Animation Blueprint AnimGraph"));
        if (Kind == TEXT("pose_snapshot"))
        {
            const FString Mode = Str(P, TEXT("mode"));
            if (!Mode.IsEmpty() && Mode != TEXT("pin") && Mode != TEXT("named")) return AuthoringError(TEXT("Snapshot mode must be pin or named"));
            if (Mode == TEXT("named") && Str(P, TEXT("snapshot_name")).IsEmpty()) return AuthoringError(TEXT("Named snapshot requires snapshot_name"));
            auto S = NewObject<UAnimGraphNode_PoseSnapshot>(G);
            S->Node.Mode = Mode == TEXT("named") ? ESnapshotSourceMode::NamedSnapshot : ESnapshotSourceMode::SnapshotPin;
            S->Node.SnapshotName = FName(*Str(P, TEXT("snapshot_name"))); N = S;
        }
        else if (Kind == TEXT("pose_blend")) N = NewObject<UAnimGraphNode_TwoWayBlend>(G);
        else N = NewObject<UAnimGraphNode_BlendListByBool>(G);
    }
    else return AuthoringError(TEXT("Unsupported node kind: ") + Kind);

    if (!N->IsCompatibleWithGraph(G)) return AuthoringError(TEXT("Requested node type is incompatible with graph schema"));
    BP->Modify(); G->Modify();
    N->SetFlags(RF_Transactional); N->CreateNewGuid();
    double X = 0, Y = 0; P->TryGetNumberField(TEXT("x"), X); P->TryGetNumberField(TEXT("y"), Y);
    N->NodePosX = FMath::Clamp(X, -1000000.0, 1000000.0); N->NodePosY = FMath::Clamp(Y, -1000000.0, 1000000.0);
    G->AddNode(N, false, false); N->PostPlacedNewNode(); N->AllocateDefaultPins();
    double Count = 0;
    if (P->TryGetNumberField(TEXT("pin_count"), Count))
    {
        if (Count < 1 || Count > 64 || Count != FMath::FloorToDouble(Count) ||
            !(Cast<UK2Node_ExecutionSequence>(N) || Cast<UK2Node_MakeArray>(N)))
        { FBlueprintEditorUtils::RemoveNode(BP, N, true); return AuthoringError(TEXT("pin_count requires a Sequence (2..64) or MakeArray (1..64)")); }
        if (auto Sequence = Cast<UK2Node_ExecutionSequence>(N))
        {
            if (Count < 2) { FBlueprintEditorUtils::RemoveNode(BP, N, true); return AuthoringError(TEXT("Sequence requires at least two pins")); }
            for (int32 I = 2; I < Count; ++I) Sequence->AddInputPin();
        }
        if (auto Array = Cast<UK2Node_MakeArray>(N)) for (int32 I = 1; I < Count; ++I) Array->AddInputPin();
    }
    if (auto S = Cast<UAnimGraphNode_PoseSnapshot>(N))
    {
        if (S->Node.Mode == ESnapshotSourceMode::SnapshotPin)
        {
            for (auto& Optional : S->ShowPinForProperties) if (Optional.PropertyName == TEXT("Snapshot")) Optional.bShowPin = true;
            S->ReconstructNode();
            if (!S->FindPin(TEXT("Snapshot"), EGPD_Input))
            { FBlueprintEditorUtils::RemoveNode(BP, N, true); return AuthoringError(TEXT("Snapshot input could not be exposed; node removed")); }
        }
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
    return NodeJson(N);
}
}

TSharedPtr<FJsonObject> FUnrealMCPAuthoringCommands::Execute(const TSharedPtr<FJsonObject>& P)
{
    using namespace MCPAuthoring;
    const FString Op = Str(P, TEXT("operation"));
    static const TSet<FString> Operations = { TEXT("inspect_struct"), TEXT("dump"), TEXT("create_struct"), TEXT("add_struct_member"), TEXT("create_anim_blueprint"), TEXT("add_variable"), TEXT("create_function"), TEXT("add_node"), TEXT("add_parameter"), TEXT("connect"), TEXT("delete_node"), TEXT("expose_anim_pin"), TEXT("disconnect"), TEXT("set_pin_default") };
    if (!Operations.Contains(Op)) return AuthoringError(TEXT("Unsupported authoring operation: ") + Op);
    FString Why;
    // Read-only operations never open a transaction or dirty a package.
    if (Op == TEXT("inspect_struct"))
    {
        auto S = LoadObject<UUserDefinedStruct>(nullptr, *Str(P, TEXT("asset_path")));
        return S ? StructDump(S) : AuthoringError(TEXT("User Defined Struct not found"));
    }
    if (Op == TEXT("dump"))
    {
        auto BP = FUnrealMCPCommonUtils::FindBlueprint(Str(P, TEXT("blueprint_name")));
        return BP ? Dump(BP) : AuthoringError(TEXT("Blueprint not found"));
    }
    const FScopedTransaction Transaction(NSLOCTEXT("UnrealMCP", "Authoring", "UnrealMCP Blueprint authoring"));
    if (Op == TEXT("create_struct"))
    {
        const FString Path = Str(P, TEXT("asset_path"));
        if (!NewPath(Path, Why)) return AuthoringError(Why);
        auto S = FStructureEditorUtils::CreateUserDefinedStruct(CreatePackage(*Path), FName(*FPackageName::GetLongPackageAssetName(Path)), RF_Public | RF_Standalone | RF_Transactional);
        if (!S) return AuthoringError(TEXT("CreateUserDefinedStruct failed"));
        FAssetRegistryModule::AssetCreated(S); S->MarkPackageDirty();
        return StructDump(S);
    }
    if (Op == TEXT("add_struct_member"))
    {
        auto S = LoadObject<UUserDefinedStruct>(nullptr, *Str(P, TEXT("asset_path")));
        if (!S) return AuthoringError(TEXT("User Defined Struct not found"));
        const FString Name = Str(P, TEXT("name"));
        FEdGraphPinType Type;
        if (!Identifier(Name) || !FStructureEditorUtils::IsUniqueVariableFriendlyName(S, Name)) return AuthoringError(TEXT("Member name must be a unique identifier"));
        if (!PinType(P, Type, Why) || !FStructureEditorUtils::CanHaveAMemberVariableOfType(S, Type, &Why)) return AuthoringError(Why);
        S->Modify();
        if (!FStructureEditorUtils::AddVariable(S, Type)) return AuthoringError(TEXT("AddVariable rejected struct member"));
        const FGuid Id = FStructureEditorUtils::GetVarDesc(S).Last().VarGuid;
        if (!FStructureEditorUtils::RenameVariable(S, Id, Name))
        { FStructureEditorUtils::RemoveVariable(S, Id); return AuthoringError(TEXT("Member rename failed; added member removed")); }
        FStructureEditorUtils::CompileStructure(S);
        if (S->Status != UDSS_UpToDate)
        { FStructureEditorUtils::RemoveVariable(S, Id); return AuthoringError(TEXT("Struct compilation failed; added member removed")); }
        S->MarkPackageDirty(); return StructDump(S);
    }
    if (Op == TEXT("create_anim_blueprint"))
    {
        const FString Path = Str(P, TEXT("asset_path"));
        if (!NewPath(Path, Why)) return AuthoringError(Why);
        auto Skeleton = LoadObject<USkeleton>(nullptr, *Str(P, TEXT("skeleton_path")));
        if (!Skeleton) return AuthoringError(TEXT("skeleton_path did not resolve to USkeleton"));
        FString ParentPath = Str(P, TEXT("parent_class"));
        if (ParentPath.IsEmpty()) ParentPath = TEXT("/Script/Engine.AnimInstance");
        auto Parent = LoadClass<UAnimInstance>(nullptr, *ParentPath);
        if (!Parent || !FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent)) return AuthoringError(TEXT("Invalid Blueprintable AnimInstance parent"));
        auto Factory = NewObject<UAnimBlueprintFactory>(); Factory->ParentClass = Parent; Factory->TargetSkeleton = Skeleton;
        auto ABP = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(UAnimBlueprint::StaticClass(), CreatePackage(*Path), FName(*FPackageName::GetLongPackageAssetName(Path)), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
        if (!ABP || ABP->ParentClass != Parent || ABP->TargetSkeleton != Skeleton) return AuthoringError(TEXT("AnimBlueprintFactory failed class/skeleton verification"));
        FAssetRegistryModule::AssetCreated(ABP); ABP->MarkPackageDirty(); return Dump(ABP);
    }
    auto BP = FUnrealMCPCommonUtils::FindBlueprint(Str(P, TEXT("blueprint_name")));
    if (!BP) return AuthoringError(TEXT("Blueprint not found"));
    if (Op == TEXT("add_variable"))
    {
        FEdGraphPinType Type;
        const FName Name(*Str(P, TEXT("name")));
        if (!Identifier(Name.ToString()) || !UniqueName(BP, Name.ToString())) return AuthoringError(TEXT("Variable name must be a unique identifier"));
        if (!PinType(P, Type, Why)) return AuthoringError(Why);
        BP->Modify();
        if (!FBlueprintEditorUtils::AddMemberVariable(BP, Name, Type)) return AuthoringError(TEXT("AddMemberVariable rejected requested type"));
        FBlueprintEditorUtils::SetBlueprintOnlyEditableFlag(BP, Name, !Flag(P, TEXT("editable")));
        auto R = Success(); R->SetStringField(TEXT("name"), Name.ToString()); R->SetObjectField(TEXT("type"), TypeJson(Type)); return R;
    }
    if (Op == TEXT("create_function"))
    {
        const FString Name = Str(P, TEXT("name"));
        if (!Identifier(Name) || !UniqueName(BP, Name) || Graph(BP, Name)) return AuthoringError(TEXT("Function name must be a unique identifier"));
        BP->Modify();
        auto G = FBlueprintEditorUtils::CreateNewGraph(BP, FName(*Name), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
        FBlueprintEditorUtils::AddFunctionGraph<UClass>(BP, G, true, nullptr);
        for (UEdGraphNode* N : G->Nodes) if (auto Entry = Cast<UK2Node_FunctionEntry>(N)) Entry->AddExtraFlags(FUNC_Public | FUNC_BlueprintCallable);
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP); return Dump(BP);
    }
    UEdGraph* G = Graph(BP, Str(P, TEXT("graph_name")));
    if (!G) return AuthoringError(TEXT("Graph not found or ambiguous; provide graph_name or full graph path"));
    if (Op == TEXT("add_node")) return AddNode(BP, G, P);
    if (Op == TEXT("add_parameter"))
    {
        FEdGraphPinType Type;
        if (!PinType(P, Type, Why)) return AuthoringError(Why);
        const FString Name = Str(P, TEXT("name"));
        if (!Identifier(Name)) return AuthoringError(TEXT("Invalid parameter identifier"));
        auto Editable = Cast<UK2Node_EditablePinBase>(Node(G, Str(P, TEXT("node_id"))));
        if (!Editable || !(Cast<UK2Node_FunctionEntry>(Editable) || Cast<UK2Node_FunctionResult>(Editable) || Cast<UK2Node_CustomEvent>(Editable))) return AuthoringError(TEXT("Parameter target must be a function entry/result or Custom Event"));
        const auto Direction = Cast<UK2Node_FunctionResult>(Editable) ? EGPD_Input : EGPD_Output;
        FText Reason;
        if (Editable->FindPin(FName(*Name)) || !Editable->CanCreateUserDefinedPin(Type, Direction, Reason)) return AuthoringError(TEXT("Parameter rejected: ") + Reason.ToString());
        BP->Modify(); Editable->Modify();
        if (!Editable->CreateUserDefinedPin(FName(*Name), Type, Direction, false)) return AuthoringError(TEXT("CreateUserDefinedPin failed"));
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP); return NodeJson(Editable);
    }
    UEdGraphNode* N = Node(G, Str(P, TEXT("node_id")));
    if (Op == TEXT("connect"))
    {
        UEdGraphNode* Target = Node(G, Str(P, TEXT("target_node_id")));
        UEdGraphPin* A = N ? N->FindPin(FName(*Str(P, TEXT("pin"))), EGPD_Output) : nullptr;
        UEdGraphPin* B = Target ? Target->FindPin(FName(*Str(P, TEXT("target_pin"))), EGPD_Input) : nullptr;
        if (!A || !B) return AuthoringError(TEXT("Source output or target input pin not found in graph"));
        auto Response = G->GetSchema()->CanCreateConnection(A, B);
        if (Response.Response == CONNECT_RESPONSE_DISALLOW) return AuthoringError(Response.Message.ToString());
        // Require explicit disconnect rather than silently replacing existing wiring.
        if (Response.Response != CONNECT_RESPONSE_MAKE) return AuthoringError(TEXT("Connection would replace links or insert a conversion; disconnect explicitly or add an explicit conversion node"));
        BP->Modify(); G->Modify(); N->Modify(); Target->Modify();
        if (!G->GetSchema()->TryCreateConnection(A, B) || !A->LinkedTo.Contains(B)) return AuthoringError(TEXT("Schema rejected connection"));
        FBlueprintEditorUtils::MarkBlueprintAsModified(BP); return NodeJson(Target);
    }
    if (!N) return AuthoringError(TEXT("Node ID not found in requested graph"));
    if (Op == TEXT("delete_node"))
    {
        if (!N->CanUserDeleteNode()) return AuthoringError(TEXT("Node is protected by its schema"));
        BP->Modify(); G->Modify(); N->Modify();
        FBlueprintEditorUtils::RemoveNode(BP, N, true); return Success();
    }
    if (Op == TEXT("expose_anim_pin"))
    {
        auto Anim = Cast<UAnimGraphNode_Base>(N);
        if (!Anim) return AuthoringError(TEXT("Target is not an AnimGraph node"));
        const FName Name(*Str(P, TEXT("pin")));
        for (auto& Optional : Anim->ShowPinForProperties) if (Optional.PropertyName == Name && Optional.bCanToggleVisibility)
        {
            BP->Modify(); Anim->Modify(); Optional.bShowPin = true; Anim->ReconstructNode();
            FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
            if (!Anim->FindPin(Name)) return AuthoringError(TEXT("Property changed but pin was not generated; inspect node"));
            return NodeJson(Anim);
        }
        return AuthoringError(TEXT("Requested property is not an exposable animation pin"));
    }
    UEdGraphPin* Pin = N->FindPin(FName(*Str(P, TEXT("pin"))));
    if (!Pin) return AuthoringError(TEXT("Pin not found"));
    if (Op == TEXT("disconnect"))
    {
        BP->Modify(); N->Modify(); G->GetSchema()->BreakPinLinks(*Pin, true);
        FBlueprintEditorUtils::MarkBlueprintAsModified(BP); return NodeJson(N);
    }
    if (Op == TEXT("set_pin_default"))
    {
        if (Pin->Direction != EGPD_Input || Pin->LinkedTo.Num() || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) return AuthoringError(TEXT("Default requires an unconnected data input"));
        FString Value;
        if (!P->TryGetStringField(TEXT("value"), Value)) return AuthoringError(TEXT("value must be supplied as a string"));
        UObject* Object = nullptr;
        const bool IsObject = Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Object || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Class;
        if (IsObject && !Value.IsEmpty() && Value != TEXT("None"))
        { Object = LoadObject<UObject>(nullptr, *Value); if (!Object) return AuthoringError(TEXT("Default object path did not resolve")); }
        const FText Text = FText::FromString(Value);
        const FString Invalid = G->GetSchema()->IsPinDefaultValid(Pin, IsObject ? TEXT("") : Value, Object, Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text ? Text : FText());
        if (!Invalid.IsEmpty()) return AuthoringError(Invalid);
        BP->Modify(); N->Modify();
        if (IsObject) G->GetSchema()->TrySetDefaultObject(*Pin, Object);
        else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text) G->GetSchema()->TrySetDefaultText(*Pin, Text);
        else G->GetSchema()->TrySetDefaultValue(*Pin, Value);
        if ((IsObject && Pin->DefaultObject != Object) ||
            (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text && !Pin->DefaultTextValue.EqualTo(Text)))
            return AuthoringError(TEXT("Schema did not apply the requested default; inspect node"));
        FBlueprintEditorUtils::MarkBlueprintAsModified(BP); return NodeJson(N);
    }
    return AuthoringError(TEXT("Unsupported authoring operation: ") + Op);
}
