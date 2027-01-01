using System;
using System.Runtime.InteropServices;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// 引擎函数表的**委托化视图** —— 把 <see cref="ShitApiTableRaw"/> 里 85 个
    /// 裸函数指针转成强类型委托，一次完成、全程复用。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么集中在一处转换。</b> 85 个 <c>Marshal.GetDelegateForFunctionPointer</c>
    /// 调用如果散落到各后端里，每个后端都会各转一遍（85 次变 200 次），而且
    /// 每个签名都可能写错。委托签名写错在 x64 上往往**不会崩**（多余参数被忽略、
    /// 返回值寄存器对得上就"看着正常"），症状是"某个字段偶尔读到垃圾"。
    /// 因此：签名只在这里写一次，转换只在 <see cref="Create"/> 里做一次。
    /// </para>
    /// <para>
    /// <b>全部用 <see cref="CallingConvention.Cdecl"/>。</b> 与 C 侧
    /// <c>SHIT_CALL</c>（Windows 上显式 <c>__cdecl</c>）对应。不能用
    /// <see cref="CallingConvention.Winapi"/>：它在 32 位下会变成 stdcall，
    /// 而头文件钉死了 cdecl。x64 上两者恰好一致，所以这个错误**只在 32 位暴露**——
    /// 也就是说写错了不会有任何反馈，直到有人编译 32 位。
    /// </para>
    /// <para>
    /// <c>ShitBool</c> 在 C 侧是 <c>int32_t</c>（刻意不用 <c>bool</c>，理由见
    /// <c>ShitApi.h</c>），所以这里全部用 <see cref="int"/>，再由调用方
    /// <c>!= 0</c> 转 <c>bool</c>。**不要**用 <c>[MarshalAs(UnmanagedType.Bool)]</c>：
    /// 那是 4 字节 BOOL 的语义，而这里要的是精确的 int32。
    /// </para>
    /// </remarks>
    internal sealed class EngineApi
    {
        // ── 委托签名（与 ShitApi.h 逐条对应）──
        //
        // 命名规则与 C 侧一致：<组>_<动作>。返回 ShitBool 的一律是 int。

        internal delegate void LogWriteFn(int level, IntPtr utf8Message);

        internal delegate float  TimeGetDeltaTimeFn();
        internal delegate double TimeGetTotalTimeFn();
        internal delegate int    TimeGetTargetFpsFn();
        internal delegate void   TimeSetTargetFpsFn(int fps);

        internal delegate int          InputBoolFn(int code);
        internal delegate NativeVector2 InputVector2Fn();
        internal delegate int          InputStringBoolFn(IntPtr utf8);
        internal delegate float        InputStringFloatFn(IntPtr utf8);

        internal delegate int    SceneStringFn(IntPtr buffer, uint capacity);
        internal delegate ulong  SceneGenerationFn();
        internal delegate int    SceneGameObjectsFn(IntPtr buffer, uint capacity);
        internal delegate ulong  SceneFindFn(IntPtr utf8Name);
        internal delegate ulong  SceneCreateFn(IntPtr utf8Name);
        internal delegate int    SceneLoadFn(IntPtr utf8Path);
        internal delegate int    SceneSystemCountFn();
        internal delegate int    SceneSystemNameAtFn(int index, IntPtr buffer, uint capacity);
        internal delegate int    SceneRegisterSystemFn(IntPtr utf8TypeName);
        internal delegate void   SceneUnregisterSystemFn(IntPtr utf8TypeName);
        internal delegate void   SceneSetSystemPriorityFn(IntPtr utf8TypeName, int priority);

        internal delegate int    GameObjectBoolFn(ulong self);
        internal delegate int    GameObjectStringFn(ulong self, IntPtr buffer, uint capacity);
        internal delegate void   GameObjectSetStringFn(ulong self, IntPtr utf8);
        internal delegate void   GameObjectSetBoolFn(ulong self, int value);
        internal delegate void   GameObjectDestroyFn(ulong self);
        internal delegate ulong  GameObjectGetFn(ulong self);
        internal delegate void   GameObjectSetParentFn(ulong self, ulong parent);
        internal delegate int    GameObjectChildrenFn(ulong self, IntPtr buffer, uint capacity);

        internal delegate ulong  GameObjectComponentFn(ulong self, IntPtr utf8TypeName);
        internal delegate int    GameObjectRemoveComponentFn(ulong self, IntPtr utf8TypeName);
        internal delegate int    GameObjectComponentsFn(ulong self, IntPtr buffer, uint capacity);
        internal delegate int    ComponentBoolFn(ulong self);
        internal delegate int    ComponentStringFn(ulong self, IntPtr buffer, uint capacity);
        internal delegate uint   ComponentUInt32Fn(ulong self);
        internal delegate ulong  ComponentOwnerFn(ulong self);

        internal delegate NativeVector2 TransformGetVector2Fn(ulong self);
        internal delegate void          TransformSetVector2Fn(ulong self, NativeVector2 value);
        internal delegate float         TransformGetFloatFn(ulong self);
        internal delegate void          TransformSetFloatFn(ulong self, float value);

        internal delegate int  ComponentIntFn(ulong self);
        internal delegate void ComponentSetIntFn(ulong self, int value);
        internal delegate void ComponentSetBoolFn(ulong self, int value);

        internal delegate int  ComponentStringOutFn(ulong self, IntPtr buffer, uint capacity);
        internal delegate void ComponentStringInFn(ulong self, IntPtr utf8);
        internal delegate int  ComponentFlippedFn(ulong self);

        internal delegate void  ComponentVoidFn(ulong self);
        internal delegate float ComponentGetFloatFn(ulong self);
        internal delegate void  ComponentSetFloatFn(ulong self, float value);
        internal delegate int   ComponentLoopFn(ulong self);
        internal delegate void  ComponentSetLoopFn(ulong self, int value);

        internal delegate int           RigidBodyTypeFn(ulong self);
        internal delegate void          RigidBodySetTypeFn(ulong self, int value);
        internal delegate int           RigidBodyFixedRotFn(ulong self);
        internal delegate void          RigidBodySetFixedRotFn(ulong self, int value);
        internal delegate NativeVector2 RigidBodyVelocityFn(ulong self);
        internal delegate void          RigidBodySetVelocityFn(ulong self, NativeVector2 value);
        internal delegate void          RigidBodyForceFn(ulong self, NativeVector2 v, int wake);
        internal delegate void          RigidBodyImpulseFn(ulong self, NativeVector2 v, int wake);
        internal delegate void          RigidBodySetTransformFn(ulong self, NativeVector2 pos, float deg);

        internal delegate void ComponentSetStringFn(IntPtr utf8);
        internal delegate int  ResourceStringFn(IntPtr buffer, uint capacity);
        internal delegate int  ResourceResolveFn(IntPtr utf8, IntPtr buffer, uint capacity);

        internal delegate int    ComponentJsonGetFn(ulong self, IntPtr utf8Name, IntPtr buffer, uint capacity);
        internal delegate int    ComponentJsonSetFn(ulong self, IntPtr utf8Name, IntPtr utf8Json);
        internal delegate ulong  SceneInstantiatePrefabFn(IntPtr utf8Path, IntPtr utf8Name);
        internal delegate void   ComponentNameFloatFn(ulong self, IntPtr utf8Name, float value);
        internal delegate void   ComponentNameBoolFn(ulong self, IntPtr utf8Name, int value);
        internal delegate void   ComponentNameVoidFn(ulong self, IntPtr utf8Name);
        internal delegate int    ComponentNameIntFn(ulong self, IntPtr utf8Name);
        internal delegate NativeVector2 ComponentTransformVectorFn(ulong self, NativeVector2 value);

        // ── 转换后的委托实例（只在 Create 里赋值一次）──

        internal LogWriteFn? Log_Write;

        internal TimeGetDeltaTimeFn? Time_GetDeltaTime;
        internal TimeGetTotalTimeFn? Time_GetTotalTime;
        internal TimeGetTargetFpsFn? Time_GetTargetFps;
        internal TimeSetTargetFpsFn? Time_SetTargetFps;

        internal InputBoolFn? Input_IsKeyDown;
        internal InputBoolFn? Input_IsKeyPressed;
        internal InputBoolFn? Input_IsKeyReleased;
        internal InputBoolFn? Input_IsMouseButtonDown;
        internal InputBoolFn? Input_IsMouseButtonPressed;
        internal InputBoolFn? Input_IsMouseButtonReleased;
        internal InputVector2Fn? Input_GetMousePosition;
        internal InputVector2Fn? Input_GetMouseScroll;
        internal InputStringBoolFn? Input_IsActionDown;
        internal InputStringBoolFn? Input_IsActionPressed;
        internal InputStringBoolFn? Input_IsActionReleased;
        internal InputStringFloatFn? Input_GetAxis;

        internal SceneStringFn? Scene_GetName;
        internal SceneGenerationFn? Scene_GetGeneration;
        internal SceneGameObjectsFn? Scene_GetGameObjects;
        internal SceneFindFn? Scene_FindGameObject;
        internal SceneCreateFn? Scene_CreateGameObject;
        internal SceneLoadFn? Scene_LoadFromFile;
        internal SceneSystemCountFn? Scene_GetSystemCount;
        internal SceneSystemNameAtFn? Scene_GetSystemNameAt;
        internal SceneRegisterSystemFn? Scene_RegisterSystem;
        internal SceneUnregisterSystemFn? Scene_UnregisterSystem;
        internal SceneSetSystemPriorityFn? Scene_SetSystemPriority;

        internal GameObjectBoolFn? GameObject_IsAlive;
        internal GameObjectStringFn? GameObject_GetName;
        internal GameObjectSetStringFn? GameObject_SetName;
        internal GameObjectStringFn? GameObject_GetTag;
        internal GameObjectSetStringFn? GameObject_SetTag;
        internal GameObjectBoolFn? GameObject_IsActive;
        internal GameObjectSetBoolFn? GameObject_SetActive;
        internal GameObjectBoolFn? GameObject_IsActiveInHierarchy;
        internal GameObjectDestroyFn? GameObject_Destroy;
        internal GameObjectGetFn? GameObject_GetParent;
        internal GameObjectSetParentFn? GameObject_SetParent;
        internal GameObjectChildrenFn? GameObject_GetChildren;

        internal GameObjectComponentFn? GameObject_GetComponent;
        internal GameObjectComponentFn? GameObject_AddComponent;
        internal GameObjectRemoveComponentFn? GameObject_RemoveComponent;
        internal GameObjectComponentFn? GameObject_HasComponent;
        internal GameObjectComponentsFn? GameObject_GetComponents;
        internal ComponentBoolFn? Component_IsAlive;
        internal ComponentStringFn? Component_GetTypeName;
        internal ComponentUInt32Fn? Component_GetTypeId;
        internal ComponentOwnerFn? Component_GetOwner;

        internal TransformGetVector2Fn? Transform_GetPosition;
        internal TransformSetVector2Fn? Transform_SetPosition;
        internal TransformGetVector2Fn? Transform_GetScale;
        internal TransformSetVector2Fn? Transform_SetScale;
        internal TransformGetFloatFn? Transform_GetRotation;
        internal TransformSetFloatFn? Transform_SetRotation;

        internal ComponentIntFn? Renderer_GetZIndex;
        internal ComponentSetIntFn? Renderer_SetZIndex;
        internal ComponentBoolFn? Renderer_IsVisible;
        internal ComponentSetBoolFn? Renderer_SetVisible;

        internal ComponentStringOutFn? Sprite_GetTexturePath;
        internal ComponentStringInFn? Sprite_SetTexturePath;
        internal ComponentBoolFn? Sprite_IsFlipped;
        internal ComponentSetBoolFn? Sprite_SetFlipped;

        internal ComponentStringOutFn? AudioSource_GetAudioPath;
        internal ComponentStringInFn? AudioSource_SetAudioPath;
        internal ComponentVoidFn? AudioSource_Play;
        internal ComponentVoidFn? AudioSource_Stop;
        internal ComponentVoidFn? AudioSource_Pause;
        internal ComponentGetFloatFn? AudioSource_GetVolume;
        internal ComponentSetFloatFn? AudioSource_SetVolume;
        internal ComponentBoolFn? AudioSource_IsLoop;
        internal ComponentSetBoolFn? AudioSource_SetLoop;

        internal ComponentBoolFn? RigidBody_HasValidBody;
        internal RigidBodyTypeFn? RigidBody_GetBodyType;
        internal RigidBodySetTypeFn? RigidBody_SetBodyType;
        internal ComponentGetFloatFn? RigidBody_GetGravityScale;
        internal ComponentSetFloatFn? RigidBody_SetGravityScale;
        internal ComponentGetFloatFn? RigidBody_GetLinearDamping;
        internal ComponentSetFloatFn? RigidBody_SetLinearDamping;
        internal ComponentBoolFn? RigidBody_IsFixedRotation;
        internal ComponentSetBoolFn? RigidBody_SetFixedRotation;
        internal RigidBodyVelocityFn? RigidBody_GetLinearVelocity;
        internal RigidBodySetVelocityFn? RigidBody_SetLinearVelocity;
        internal RigidBodyForceFn? RigidBody_ApplyForce;
        internal RigidBodyForceFn? RigidBody_ApplyForceToCenter;
        internal RigidBodyImpulseFn? RigidBody_ApplyImpulse;
        internal RigidBodySetTransformFn? RigidBody_SetTransform;

        internal ComponentSetStringFn? Resource_SetAssetRoot;
        internal ResourceStringFn? Resource_GetAssetRoot;
        internal ResourceResolveFn? Resource_ResolvePath;

        internal ComponentJsonGetFn? Component_GetFieldJson;
        internal ComponentJsonSetFn? Component_SetFieldJson;
        internal ComponentJsonGetFn? Component_GetPropertyJson;
        internal ComponentJsonSetFn? Component_SetPropertyJson;

        internal SceneInstantiatePrefabFn? Scene_InstantiatePrefab;

        internal ComponentNameFloatFn? Animator_SetFloat;
        internal ComponentNameBoolFn? Animator_SetBool;
        internal ComponentNameVoidFn? Animator_SetTrigger;
        internal ComponentIntFn? Animator_GetStateCount;
        internal ComponentIntFn? Animator_GetCurrentStateIndex;
        internal ComponentStringOutFn? Animator_GetCurrentStateName;
        internal ComponentSetIntFn? Animator_SetCurrentState;

        internal ComponentNameIntFn? Animation_Play;
        internal ComponentVoidFn? Animation_Stop;
        internal ComponentVoidFn? Animation_Pause;
        internal ComponentVoidFn? Animation_Resume;
        internal ComponentBoolFn? Animation_IsPlaying;
        internal ComponentStringOutFn? Animation_GetCurrentName;

        internal ComponentTransformVectorFn? Camera_WorldToScreen;
        internal ComponentTransformVectorFn? Camera_ScreenToWorld;

        /// <summary>引擎报告的 ABI 版本（诊断用）。</summary>
        internal uint AbiVersion { get; private set; }

        /// <summary>引擎报告的表大小（诊断用）。</summary>
        internal uint StructSize { get; private set; }

        /// <summary>
        /// 从引擎取表并转成委托。
        /// </summary>
        /// <param name="requestedAbiVersion">宿主编译时的 ABI 版本。</param>
        /// <returns>成功返回实例；引擎不可用/版本不可用时 <see langword="null"/>。</returns>
        internal static EngineApi? Create(uint requestedAbiVersion)
        {
            IntPtr tablePtr = NativeEngine.GetApi(requestedAbiVersion);
            if (tablePtr == IntPtr.Zero) return null;

            var raw = Marshal.PtrToStructure<ShitApiTableRaw>(tablePtr);
            var api = new EngineApi
            {
                StructSize = raw.StructSize,
                AbiVersion = raw.AbiVersion,
            };

            // structSize 是"引擎声明的表有多大"。我们按自己编译时的结构体读，
            // 两者取较小值就是双方都认识的边界。若引擎的表比我们的小，
            // 后面的字段**不能碰**（读越界 = 随机指针），所以这里先算可用边界。
            int available = (int)(raw.StructSize / IntPtr.Size);

            // 逐字段转委托。用 `if (available >= N)` 保护而不是全部无条件转：
            // 旧引擎 + 新宿主时，末尾字段是垃圾内存，转成委托会在**调用时**跳到
            // 随机地址（比读越界更晚暴露，更难查）。
            int index = 0;
            api.Log_Write = Conv<LogWriteFn>(raw.Log_Write, ref index, available);

            api.Time_GetDeltaTime = Conv<TimeGetDeltaTimeFn>(raw.Time_GetDeltaTime, ref index, available);
            api.Time_GetTotalTime = Conv<TimeGetTotalTimeFn>(raw.Time_GetTotalTime, ref index, available);
            api.Time_GetTargetFps = Conv<TimeGetTargetFpsFn>(raw.Time_GetTargetFps, ref index, available);
            api.Time_SetTargetFps = Conv<TimeSetTargetFpsFn>(raw.Time_SetTargetFps, ref index, available);

            api.Input_IsKeyDown = Conv<InputBoolFn>(raw.Input_IsKeyDown, ref index, available);
            api.Input_IsKeyPressed = Conv<InputBoolFn>(raw.Input_IsKeyPressed, ref index, available);
            api.Input_IsKeyReleased = Conv<InputBoolFn>(raw.Input_IsKeyReleased, ref index, available);
            api.Input_IsMouseButtonDown = Conv<InputBoolFn>(raw.Input_IsMouseButtonDown, ref index, available);
            api.Input_IsMouseButtonPressed = Conv<InputBoolFn>(raw.Input_IsMouseButtonPressed, ref index, available);
            api.Input_IsMouseButtonReleased = Conv<InputBoolFn>(raw.Input_IsMouseButtonReleased, ref index, available);
            api.Input_GetMousePosition = Conv<InputVector2Fn>(raw.Input_GetMousePosition, ref index, available);
            api.Input_GetMouseScroll = Conv<InputVector2Fn>(raw.Input_GetMouseScroll, ref index, available);
            api.Input_IsActionDown = Conv<InputStringBoolFn>(raw.Input_IsActionDown, ref index, available);
            api.Input_IsActionPressed = Conv<InputStringBoolFn>(raw.Input_IsActionPressed, ref index, available);
            api.Input_IsActionReleased = Conv<InputStringBoolFn>(raw.Input_IsActionReleased, ref index, available);
            api.Input_GetAxis = Conv<InputStringFloatFn>(raw.Input_GetAxis, ref index, available);

            api.Scene_GetName = Conv<SceneStringFn>(raw.Scene_GetName, ref index, available);
            api.Scene_GetGeneration = Conv<SceneGenerationFn>(raw.Scene_GetGeneration, ref index, available);
            api.Scene_GetGameObjects = Conv<SceneGameObjectsFn>(raw.Scene_GetGameObjects, ref index, available);
            api.Scene_FindGameObject = Conv<SceneFindFn>(raw.Scene_FindGameObject, ref index, available);
            api.Scene_CreateGameObject = Conv<SceneCreateFn>(raw.Scene_CreateGameObject, ref index, available);
            api.Scene_LoadFromFile = Conv<SceneLoadFn>(raw.Scene_LoadFromFile, ref index, available);
            api.Scene_GetSystemCount = Conv<SceneSystemCountFn>(raw.Scene_GetSystemCount, ref index, available);
            api.Scene_GetSystemNameAt = Conv<SceneSystemNameAtFn>(raw.Scene_GetSystemNameAt, ref index, available);
            api.Scene_RegisterSystem = Conv<SceneRegisterSystemFn>(raw.Scene_RegisterSystem, ref index, available);
            api.Scene_UnregisterSystem = Conv<SceneUnregisterSystemFn>(raw.Scene_UnregisterSystem, ref index, available);
            api.Scene_SetSystemPriority = Conv<SceneSetSystemPriorityFn>(raw.Scene_SetSystemPriority, ref index, available);

            api.GameObject_IsAlive = Conv<GameObjectBoolFn>(raw.GameObject_IsAlive, ref index, available);
            api.GameObject_GetName = Conv<GameObjectStringFn>(raw.GameObject_GetName, ref index, available);
            api.GameObject_SetName = Conv<GameObjectSetStringFn>(raw.GameObject_SetName, ref index, available);
            api.GameObject_GetTag = Conv<GameObjectStringFn>(raw.GameObject_GetTag, ref index, available);
            api.GameObject_SetTag = Conv<GameObjectSetStringFn>(raw.GameObject_SetTag, ref index, available);
            api.GameObject_IsActive = Conv<GameObjectBoolFn>(raw.GameObject_IsActive, ref index, available);
            api.GameObject_SetActive = Conv<GameObjectSetBoolFn>(raw.GameObject_SetActive, ref index, available);
            api.GameObject_IsActiveInHierarchy = Conv<GameObjectBoolFn>(raw.GameObject_IsActiveInHierarchy, ref index, available);
            api.GameObject_Destroy = Conv<GameObjectDestroyFn>(raw.GameObject_Destroy, ref index, available);
            api.GameObject_GetParent = Conv<GameObjectGetFn>(raw.GameObject_GetParent, ref index, available);
            api.GameObject_SetParent = Conv<GameObjectSetParentFn>(raw.GameObject_SetParent, ref index, available);
            api.GameObject_GetChildren = Conv<GameObjectChildrenFn>(raw.GameObject_GetChildren, ref index, available);

            api.GameObject_GetComponent = Conv<GameObjectComponentFn>(raw.GameObject_GetComponent, ref index, available);
            api.GameObject_AddComponent = Conv<GameObjectComponentFn>(raw.GameObject_AddComponent, ref index, available);
            api.GameObject_RemoveComponent = Conv<GameObjectRemoveComponentFn>(raw.GameObject_RemoveComponent, ref index, available);
            api.GameObject_HasComponent = Conv<GameObjectComponentFn>(raw.GameObject_HasComponent, ref index, available);
            api.GameObject_GetComponents = Conv<GameObjectComponentsFn>(raw.GameObject_GetComponents, ref index, available);
            api.Component_IsAlive = Conv<ComponentBoolFn>(raw.Component_IsAlive, ref index, available);
            api.Component_GetTypeName = Conv<ComponentStringFn>(raw.Component_GetTypeName, ref index, available);
            api.Component_GetTypeId = Conv<ComponentUInt32Fn>(raw.Component_GetTypeId, ref index, available);
            api.Component_GetOwner = Conv<ComponentOwnerFn>(raw.Component_GetOwner, ref index, available);

            api.Transform_GetPosition = Conv<TransformGetVector2Fn>(raw.Transform_GetPosition, ref index, available);
            api.Transform_SetPosition = Conv<TransformSetVector2Fn>(raw.Transform_SetPosition, ref index, available);
            api.Transform_GetScale = Conv<TransformGetVector2Fn>(raw.Transform_GetScale, ref index, available);
            api.Transform_SetScale = Conv<TransformSetVector2Fn>(raw.Transform_SetScale, ref index, available);
            api.Transform_GetRotation = Conv<TransformGetFloatFn>(raw.Transform_GetRotation, ref index, available);
            api.Transform_SetRotation = Conv<TransformSetFloatFn>(raw.Transform_SetRotation, ref index, available);

            api.Renderer_GetZIndex = Conv<ComponentIntFn>(raw.Renderer_GetZIndex, ref index, available);
            api.Renderer_SetZIndex = Conv<ComponentSetIntFn>(raw.Renderer_SetZIndex, ref index, available);
            api.Renderer_IsVisible = Conv<ComponentBoolFn>(raw.Renderer_IsVisible, ref index, available);
            api.Renderer_SetVisible = Conv<ComponentSetBoolFn>(raw.Renderer_SetVisible, ref index, available);

            api.Sprite_GetTexturePath = Conv<ComponentStringOutFn>(raw.Sprite_GetTexturePath, ref index, available);
            api.Sprite_SetTexturePath = Conv<ComponentStringInFn>(raw.Sprite_SetTexturePath, ref index, available);
            api.Sprite_IsFlipped = Conv<ComponentBoolFn>(raw.Sprite_IsFlipped, ref index, available);
            api.Sprite_SetFlipped = Conv<ComponentSetBoolFn>(raw.Sprite_SetFlipped, ref index, available);

            api.AudioSource_GetAudioPath = Conv<ComponentStringOutFn>(raw.AudioSource_GetAudioPath, ref index, available);
            api.AudioSource_SetAudioPath = Conv<ComponentStringInFn>(raw.AudioSource_SetAudioPath, ref index, available);
            api.AudioSource_Play = Conv<ComponentVoidFn>(raw.AudioSource_Play, ref index, available);
            api.AudioSource_Stop = Conv<ComponentVoidFn>(raw.AudioSource_Stop, ref index, available);
            api.AudioSource_Pause = Conv<ComponentVoidFn>(raw.AudioSource_Pause, ref index, available);
            api.AudioSource_GetVolume = Conv<ComponentGetFloatFn>(raw.AudioSource_GetVolume, ref index, available);
            api.AudioSource_SetVolume = Conv<ComponentSetFloatFn>(raw.AudioSource_SetVolume, ref index, available);
            api.AudioSource_IsLoop = Conv<ComponentBoolFn>(raw.AudioSource_IsLoop, ref index, available);
            api.AudioSource_SetLoop = Conv<ComponentSetBoolFn>(raw.AudioSource_SetLoop, ref index, available);

            api.RigidBody_HasValidBody = Conv<ComponentBoolFn>(raw.RigidBody_HasValidBody, ref index, available);
            api.RigidBody_GetBodyType = Conv<RigidBodyTypeFn>(raw.RigidBody_GetBodyType, ref index, available);
            api.RigidBody_SetBodyType = Conv<RigidBodySetTypeFn>(raw.RigidBody_SetBodyType, ref index, available);
            api.RigidBody_GetGravityScale = Conv<ComponentGetFloatFn>(raw.RigidBody_GetGravityScale, ref index, available);
            api.RigidBody_SetGravityScale = Conv<ComponentSetFloatFn>(raw.RigidBody_SetGravityScale, ref index, available);
            api.RigidBody_GetLinearDamping = Conv<ComponentGetFloatFn>(raw.RigidBody_GetLinearDamping, ref index, available);
            api.RigidBody_SetLinearDamping = Conv<ComponentSetFloatFn>(raw.RigidBody_SetLinearDamping, ref index, available);
            api.RigidBody_IsFixedRotation = Conv<ComponentBoolFn>(raw.RigidBody_IsFixedRotation, ref index, available);
            api.RigidBody_SetFixedRotation = Conv<ComponentSetBoolFn>(raw.RigidBody_SetFixedRotation, ref index, available);
            api.RigidBody_GetLinearVelocity = Conv<RigidBodyVelocityFn>(raw.RigidBody_GetLinearVelocity, ref index, available);
            api.RigidBody_SetLinearVelocity = Conv<RigidBodySetVelocityFn>(raw.RigidBody_SetLinearVelocity, ref index, available);
            api.RigidBody_ApplyForce = Conv<RigidBodyForceFn>(raw.RigidBody_ApplyForce, ref index, available);
            api.RigidBody_ApplyForceToCenter = Conv<RigidBodyForceFn>(raw.RigidBody_ApplyForceToCenter, ref index, available);
            api.RigidBody_ApplyImpulse = Conv<RigidBodyImpulseFn>(raw.RigidBody_ApplyImpulse, ref index, available);
            api.RigidBody_SetTransform = Conv<RigidBodySetTransformFn>(raw.RigidBody_SetTransform, ref index, available);

            api.Resource_SetAssetRoot = Conv<ComponentSetStringFn>(raw.Resource_SetAssetRoot, ref index, available);
            api.Resource_GetAssetRoot = Conv<ResourceStringFn>(raw.Resource_GetAssetRoot, ref index, available);
            api.Resource_ResolvePath = Conv<ResourceResolveFn>(raw.Resource_ResolvePath, ref index, available);

            api.Component_GetFieldJson = Conv<ComponentJsonGetFn>(raw.Component_GetFieldJson, ref index, available);
            api.Component_SetFieldJson = Conv<ComponentJsonSetFn>(raw.Component_SetFieldJson, ref index, available);
            api.Component_GetPropertyJson = Conv<ComponentJsonGetFn>(raw.Component_GetPropertyJson, ref index, available);
            api.Component_SetPropertyJson = Conv<ComponentJsonSetFn>(raw.Component_SetPropertyJson, ref index, available);

            api.Scene_InstantiatePrefab = Conv<SceneInstantiatePrefabFn>(raw.Scene_InstantiatePrefab, ref index, available);

            api.Animator_SetFloat = Conv<ComponentNameFloatFn>(raw.Animator_SetFloat, ref index, available);
            api.Animator_SetBool = Conv<ComponentNameBoolFn>(raw.Animator_SetBool, ref index, available);
            api.Animator_SetTrigger = Conv<ComponentNameVoidFn>(raw.Animator_SetTrigger, ref index, available);
            api.Animator_GetStateCount = Conv<ComponentIntFn>(raw.Animator_GetStateCount, ref index, available);
            api.Animator_GetCurrentStateIndex = Conv<ComponentIntFn>(raw.Animator_GetCurrentStateIndex, ref index, available);
            api.Animator_GetCurrentStateName = Conv<ComponentStringOutFn>(raw.Animator_GetCurrentStateName, ref index, available);
            api.Animator_SetCurrentState = Conv<ComponentSetIntFn>(raw.Animator_SetCurrentState, ref index, available);

            api.Animation_Play = Conv<ComponentNameIntFn>(raw.Animation_Play, ref index, available);
            api.Animation_Stop = Conv<ComponentVoidFn>(raw.Animation_Stop, ref index, available);
            api.Animation_Pause = Conv<ComponentVoidFn>(raw.Animation_Pause, ref index, available);
            api.Animation_Resume = Conv<ComponentVoidFn>(raw.Animation_Resume, ref index, available);
            api.Animation_IsPlaying = Conv<ComponentBoolFn>(raw.Animation_IsPlaying, ref index, available);
            api.Animation_GetCurrentName = Conv<ComponentStringOutFn>(raw.Animation_GetCurrentName, ref index, available);

            api.Camera_WorldToScreen = Conv<ComponentTransformVectorFn>(raw.Camera_WorldToScreen, ref index, available);
            api.Camera_ScreenToWorld = Conv<ComponentTransformVectorFn>(raw.Camera_ScreenToWorld, ref index, available);

            return api;
        }

        /// <summary>
        /// 把单个函数指针转成委托，并在表大小不足时返回 <see langword="null"/>。
        /// </summary>
        /// <typeparam name="T">委托类型。</typeparam>
        /// <param name="ptr">函数指针。</param>
        /// <param name="index">当前字段下标（每调用一次自增，模拟"顺着结构体走"）。</param>
        /// <param name="available">引擎声明的表能容纳的指针个数。</param>
        private static T? Conv<T>(IntPtr ptr, ref int index, int available) where T : Delegate
        {
            bool inRange = index < available;
            ++index;
            if (!inRange || ptr == IntPtr.Zero) return null;
            return Marshal.GetDelegateForFunctionPointer<T>(ptr);
        }
    }
}
