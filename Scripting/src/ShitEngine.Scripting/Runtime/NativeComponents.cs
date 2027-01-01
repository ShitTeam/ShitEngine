using System;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 渲染组件基类 —对应 C++ <c>Shit::RendererComponent</c>。
    /// </summary>
    [NativeComponent(BuiltInComponentNames.Renderer)]
    public class Renderer : Component
    {
        /// <summary>构造空句柄。</summary>
        public Renderer()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public Renderer(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>渲染层级（越大越靠上）。</summary>
        public int ZIndex
        {
            get => GetFieldInt("m_zIndex");
            set => SetFieldInt("m_zIndex", value);
        }

        /// <summary>是否可见。</summary>
        public bool Visible
        {
            get => GetFieldBool("m_isVisible", true);
            set => SetFieldBool("m_isVisible", value);
        }
    }

    /// <summary>精灵渲染组件 —对应 C++ <c>Shit::SpriteRenderer</c>。</summary>
    [NativeComponent(BuiltInComponentNames.SpriteRenderer)]
    public class SpriteRenderer : Renderer
    {
        /// <summary>构造空句柄。</summary>
        public SpriteRenderer()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public SpriteRenderer(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>持久化纹理路径。</summary>
        public string TexturePath
        {
            get => GetFieldString("m_texturePath");
            set => SetFieldString("m_texturePath", value ?? "");
        }

        /// <summary>是否水平翻转。</summary>
        public bool Flipped
        {
            get => FieldIo.ReadBool(ReadPropertyJson("flipped"));
            set => WritePropertyJson("flipped", FieldIo.FormatBool(value));
        }

        /// <summary>源矩形 X。</summary>
        public float SourceRectX
        {
            get => GetPropertyFloat("sourceRectX");
            set => SetPropertyFloat("sourceRectX", value);
        }

        /// <summary>源矩形 Y。</summary>
        public float SourceRectY
        {
            get => GetPropertyFloat("sourceRectY");
            set => SetPropertyFloat("sourceRectY", value);
        }

        /// <summary>源矩形宽。</summary>
        public float SourceRectW
        {
            get => GetPropertyFloat("sourceRectW");
            set => SetPropertyFloat("sourceRectW", value);
        }

        /// <summary>源矩形高。</summary>
        public float SourceRectH
        {
            get => GetPropertyFloat("sourceRectH");
            set => SetPropertyFloat("sourceRectH", value);
        }
    }

    /// <summary>相机组件 —对应 C++ <c>Shit::CameraComponent</c>。</summary>
    [NativeComponent(BuiltInComponentNames.Camera)]
    public class Camera : Component
    {
        /// <summary>构造空句柄。</summary>
        public Camera()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public Camera(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>可见世界范围。</summary>
        public Vector2 WorldSize
        {
            get => GetFieldVector2("m_worldSize", new Vector2(1280.0f, 720.0f));
            set => SetFieldVector2("m_worldSize", value);
        }

        /// <summary>缩放系数。</summary>
        public float Zoom
        {
            get => GetFieldFloat("m_zoom", 1.0f);
            set => SetFieldFloat("m_zoom", value);
        }

        /// <summary>渲染优先级（小值先画）。</summary>
        public int Priority
        {
            get => GetFieldInt("m_priority");
            set => SetFieldInt("m_priority", value);
        }

        /// <summary>是否参与渲染。</summary>
        public bool Enabled
        {
            get => GetFieldBool("m_isEnabled", true);
            set => SetFieldBool("m_isEnabled", value);
        }

        /// <summary>世界坐标 → 屏幕像素坐标。</summary>
        public Vector2 WorldToScreen(Vector2 worldPosition) =>
            IsValid ? ScriptHost.World.CameraWorldToScreen(Uuid, worldPosition) : Vector2.Zero;

        /// <summary>屏幕像素坐标 → 世界坐标。</summary>
        public Vector2 ScreenToWorld(Vector2 screenPosition) =>
            IsValid ? ScriptHost.World.CameraScreenToWorld(Uuid, screenPosition) : Vector2.Zero;
    }

    /// <summary>音乐/音效播放组件 —对应 C++ <c>Shit::AudioSource</c>。</summary>
    [NativeComponent(BuiltInComponentNames.AudioSource)]
    public class AudioSource : Component
    {
        /// <summary>构造空句柄。</summary>
        public AudioSource()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public AudioSource(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>音频资源路径。</summary>
        public string AudioPath
        {
            get => GetFieldString("m_audioPath");
            set => SetFieldString("m_audioPath", value ?? "");
        }

        /// <summary>音量（0~1）。</summary>
        public float Volume
        {
            get => GetFieldFloat("m_volume", 1.0f);
            set => SetFieldFloat("m_volume", value);
        }

        /// <summary>是否循环播放。</summary>
        public bool Loop
        {
            get => GetFieldBool("m_loop");
            set => SetFieldBool("m_loop", value);
        }

        /// <summary>OnStart 时是否自动播放。</summary>
        public bool PlayOnStart
        {
            get => GetFieldBool("m_playOnStart", true);
            set => SetFieldBool("m_playOnStart", value);
        }

        /// <summary>开始播放当前 AudioPath。</summary>
        public void Play()
        {
            if (IsValid) ScriptHost.World.AudioPlay(Uuid);
        }

        /// <summary>停止播放。</summary>
        public void Stop()
        {
            if (IsValid) ScriptHost.World.AudioStop(Uuid);
        }

        /// <summary>暂停播放。</summary>
        public void Pause()
        {
            if (IsValid) ScriptHost.World.AudioPause(Uuid);
        }
    }

    /// <summary>2D 刚体 —对应 C++ <c>Shit::RigidBody2D</c>。</summary>
    [NativeComponent(BuiltInComponentNames.RigidBody2D)]
    public class RigidBody2D : Component
    {
        /// <summary>刚体类型（与 C++ <c>RigidBody2D::Type</c> 数值一致）。</summary>
        public enum BodyType
        {
            /// <summary>静态刚体。</summary>
            Static = 0,
            /// <summary>运动学刚体。</summary>
            Kinematic = 1,
            /// <summary>动力学刚体。</summary>
            Dynamic = 2,
        }

        /// <summary>构造空句柄。</summary>
        public RigidBody2D()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public RigidBody2D(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>刚体类型。</summary>
        public BodyType Type
        {
            get => (BodyType)GetFieldInt("m_type");
            set => SetFieldInt("m_type", (int)value);
        }

        /// <summary>重力影响系数。</summary>
        public float GravityScale
        {
            get => GetFieldFloat("m_gravityScale", 1.0f);
            set => SetFieldFloat("m_gravityScale", value);
        }

        /// <summary>线性阻尼。</summary>
        public float LinearDamping
        {
            get => GetFieldFloat("m_linearDamping");
            set => SetFieldFloat("m_linearDamping", value);
        }

        /// <summary>是否锁定旋转。</summary>
        public bool FixedRotation
        {
            get => GetFieldBool("m_fixedRotation");
            set => SetFieldBool("m_fixedRotation", value);
        }

        /// <summary>物理体是否已创建。</summary>
        public bool HasValidBody => IsValid && ScriptHost.World.RigidBodyHasValidBody(Uuid);

        /// <summary>线速度。</summary>
        public Vector2 LinearVelocity
        {
            get => IsValid ? ScriptHost.World.RigidBodyGetLinearVelocity(Uuid) : Vector2.Zero;
            set
            {
                if (IsValid) ScriptHost.World.RigidBodySetLinearVelocity(Uuid, value);
            }
        }

        /// <summary>施加力。</summary>
        public void ApplyForce(Vector2 force, bool wake = true)
        {
            if (IsValid) ScriptHost.World.RigidBodyApplyForce(Uuid, force, wake);
        }

        /// <summary>在质心施加力。</summary>
        public void ApplyForceToCenter(Vector2 force, bool wake = true)
        {
            if (IsValid) ScriptHost.World.RigidBodyApplyForceToCenter(Uuid, force, wake);
        }

        /// <summary>施加冲量。</summary>
        public void ApplyImpulse(Vector2 impulse, bool wake = true)
        {
            if (IsValid) ScriptHost.World.RigidBodyApplyImpulse(Uuid, impulse, wake);
        }

        /// <summary>直接设置刚体位置与旋转（角度制）。</summary>
        public void SetTransform(Vector2 position, float rotationDegrees)
        {
            if (IsValid) ScriptHost.World.RigidBodySetTransform(Uuid, position, rotationDegrees);
        }
    }

    /// <summary>盒子碰撞体 —对应 C++ <c>Shit::BoxCollider2D</c>。</summary>
    [NativeComponent(BuiltInComponentNames.BoxCollider2D)]
    public class BoxCollider2D : Component
    {
        /// <summary>构造空句柄。</summary>
        public BoxCollider2D()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public BoxCollider2D(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>像素尺寸。</summary>
        public Vector2 Size
        {
            get => GetFieldVector2("m_size", new Vector2(32.0f, 32.0f));
            set => SetFieldVector2("m_size", value);
        }

        /// <summary>密度。</summary>
        public float Density
        {
            get => GetFieldFloat("m_density", 1.0f);
            set => SetFieldFloat("m_density", value);
        }

        /// <summary>摩擦系数。</summary>
        public float Friction
        {
            get => GetFieldFloat("m_friction", 0.3f);
            set => SetFieldFloat("m_friction", value);
        }

        /// <summary>弹性系数。</summary>
        public float Restitution
        {
            get => GetFieldFloat("m_restitution");
            set => SetFieldFloat("m_restitution", value);
        }
    }

    /// <summary>圆形碰撞体 —对应 C++ <c>Shit::CircleCollider2D</c>。</summary>
    [NativeComponent(BuiltInComponentNames.CircleCollider2D)]
    public class CircleCollider2D : Component
    {
        /// <summary>构造空句柄。</summary>
        public CircleCollider2D()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public CircleCollider2D(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>像素半径。</summary>
        public float Radius
        {
            get => GetFieldFloat("m_radius", 16.0f);
            set => SetFieldFloat("m_radius", value);
        }

        /// <summary>密度。</summary>
        public float Density
        {
            get => GetFieldFloat("m_density", 1.0f);
            set => SetFieldFloat("m_density", value);
        }

        /// <summary>摩擦系数。</summary>
        public float Friction
        {
            get => GetFieldFloat("m_friction", 0.3f);
            set => SetFieldFloat("m_friction", value);
        }

        /// <summary>弹性系数。</summary>
        public float Restitution
        {
            get => GetFieldFloat("m_restitution");
            set => SetFieldFloat("m_restitution", value);
        }
    }

    /// <summary>2D 关节 —对应 C++ <c>Shit::Joint2D</c>。</summary>
    [NativeComponent(BuiltInComponentNames.Joint2D)]
    public class Joint2D : Component
    {
        /// <summary>关节类型（与 C++ <c>JointType</c> 数值一致）。</summary>
        public enum JointType
        {
            /// <summary>距离关节。</summary>
            Distance = 0,
            /// <summary>铰链关节。</summary>
            Revolute = 1,
            /// <summary>焊接关节。</summary>
            Weld = 2,
            /// <summary>滑动关节。</summary>
            Prismatic = 3,
        }

        /// <summary>构造空句柄。</summary>
        public Joint2D()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public Joint2D(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>关节类型。</summary>
        public JointType Type
        {
            get => (JointType)GetFieldInt("m_type");
            set => SetFieldInt("m_type", (int)value);
        }

        /// <summary>连接的另一个刚体。</summary>
        public RigidBody2D? ConnectedBody
        {
            get
            {
                ulong uuid = FieldIo.ReadUInt64(ReadFieldJson("m_connectedBody"));
                return uuid == 0 ? null : ComponentRef<RigidBody2D>.FromUuid(uuid).Get();
            }
            set => WriteFieldJson("m_connectedBody", FieldIo.FormatUInt(value is null ? 0UL : value.Uuid));
        }

        /// <summary>世界锚点。</summary>
        public Vector2 Anchor
        {
            get => GetFieldVector2("m_anchor");
            set => SetFieldVector2("m_anchor", value);
        }

        /// <summary>距离关节自然长度。</summary>
        public float Length
        {
            get => GetFieldFloat("m_length");
            set => SetFieldFloat("m_length", value);
        }

        /// <summary>是否作为弹簧。</summary>
        public bool EnableSpring
        {
            get => GetFieldBool("m_enableSpring");
            set => SetFieldBool("m_enableSpring", value);
        }

        /// <summary>弹簧刚度（Hz）。</summary>
        public float Hertz
        {
            get => GetFieldFloat("m_hertz", 4.0f);
            set => SetFieldFloat("m_hertz", value);
        }

        /// <summary>弹簧阻尼比。</summary>
        public float DampingRatio
        {
            get => GetFieldFloat("m_dampingRatio", 0.5f);
            set => SetFieldFloat("m_dampingRatio", value);
        }

        /// <summary>铰链电机开关。</summary>
        public bool EnableMotor
        {
            get => GetFieldBool("m_enableMotor");
            set => SetFieldBool("m_enableMotor", value);
        }

        /// <summary>电机目标角速度（度/秒）。</summary>
        public float MotorSpeed
        {
            get => GetFieldFloat("m_motorSpeed");
            set => SetFieldFloat("m_motorSpeed", value);
        }

        /// <summary>最大电机扭矩。</summary>
        public float MaxMotorTorque
        {
            get => GetFieldFloat("m_maxMotorTorque");
            set => SetFieldFloat("m_maxMotorTorque", value);
        }

        /// <summary>角度限位开关。</summary>
        public bool EnableLimit
        {
            get => GetFieldBool("m_enableLimit");
            set => SetFieldBool("m_enableLimit", value);
        }

        /// <summary>角度下限（度）。</summary>
        public float LowerAngle
        {
            get => GetFieldFloat("m_lowerAngle", -45.0f);
            set => SetFieldFloat("m_lowerAngle", value);
        }

        /// <summary>角度上限（度）。</summary>
        public float UpperAngle
        {
            get => GetFieldFloat("m_upperAngle", 45.0f);
            set => SetFieldFloat("m_upperAngle", value);
        }

        /// <summary>滑动轴方向（度）。</summary>
        public float AxisAngle
        {
            get => GetFieldFloat("m_axisAngle");
            set => SetFieldFloat("m_axisAngle", value);
        }

        /// <summary>滑动下限（像素）。</summary>
        public float LowerTranslation
        {
            get => GetFieldFloat("m_lowerTranslation", -100.0f);
            set => SetFieldFloat("m_lowerTranslation", value);
        }

        /// <summary>滑动上限（像素）。</summary>
        public float UpperTranslation
        {
            get => GetFieldFloat("m_upperTranslation", 100.0f);
            set => SetFieldFloat("m_upperTranslation", value);
        }

        /// <summary>滑动电机最大力。</summary>
        public float MaxMotorForce
        {
            get => GetFieldFloat("m_maxMotorForce");
            set => SetFieldFloat("m_maxMotorForce", value);
        }
    }

    /// <summary>动画状态机 —对应 C++ <c>Shit::Animator</c>。</summary>
    [NativeComponent(BuiltInComponentNames.Animator)]
    public class Animator : Component
    {
        /// <summary>构造空句柄。</summary>
        public Animator()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public Animator(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>状态数量。</summary>
        public int StateCount => IsValid ? ScriptHost.World.AnimatorGetStateCount(Uuid) : 0;

        /// <summary>当前状态索引（无状态时为 -1）。</summary>
        public int CurrentStateIndex =>
            IsValid ? ScriptHost.World.AnimatorGetCurrentStateIndex(Uuid) : -1;

        /// <summary>当前状态名。</summary>
        public string CurrentStateName =>
            IsValid ? ScriptHost.World.AnimatorGetCurrentStateName(Uuid) : "";

        /// <summary>设置浮点参数。</summary>
        public void SetFloat(string name, float value)
        {
            if (IsValid) ScriptHost.World.AnimatorSetFloat(Uuid, name ?? "", value);
        }

        /// <summary>设置布尔参数。</summary>
        public void SetBool(string name, bool value)
        {
            if (IsValid) ScriptHost.World.AnimatorSetBool(Uuid, name ?? "", value);
        }

        /// <summary>触发一次性参数。</summary>
        public void SetTrigger(string name)
        {
            if (IsValid) ScriptHost.World.AnimatorSetTrigger(Uuid, name ?? "");
        }

        /// <summary>强制切到指定状态。</summary>
        public void SetCurrentState(int index)
        {
            if (IsValid) ScriptHost.World.AnimatorSetCurrentState(Uuid, index);
        }
    }

    /// <summary>帧动画组件 —对应 C++ <c>Shit::AnimationComponent</c>。</summary>
    [NativeComponent(BuiltInComponentNames.Animation)]
    public class AnimationComponent : Component
    {
        /// <summary>构造空句柄。</summary>
        public AnimationComponent()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public AnimationComponent(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>当前剪辑名。</summary>
        public string CurrentName =>
            IsValid ? ScriptHost.World.AnimationGetCurrentName(Uuid) : "";

        /// <summary>是否正在播放。</summary>
        public bool IsPlaying => IsValid && ScriptHost.World.AnimationIsPlaying(Uuid);

        /// <summary>播放指定剪辑。</summary>
        public bool Play(string clipName) =>
            IsValid && ScriptHost.World.AnimationPlay(Uuid, clipName ?? "");

        /// <summary>停止。</summary>
        public void Stop()
        {
            if (IsValid) ScriptHost.World.AnimationStop(Uuid);
        }

        /// <summary>暂停。</summary>
        public void Pause()
        {
            if (IsValid) ScriptHost.World.AnimationPause(Uuid);
        }

        /// <summary>继续播放。</summary>
        public void Resume()
        {
            if (IsValid) ScriptHost.World.AnimationResume(Uuid);
        }
    }

    /// <summary>瓦片地图 —对应 C++ <c>Shit::Tilemap</c>。</summary>
    [NativeComponent(BuiltInComponentNames.Tilemap)]
    public class Tilemap : Renderer
    {
        /// <summary>构造空句柄。</summary>
        public Tilemap()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public Tilemap(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>瓦片集纹理路径。</summary>
        public string TexturePath
        {
            get => GetFieldString("m_texturePath");
            set => SetFieldString("m_texturePath", value ?? "");
        }

        /// <summary>单个瓦片纹理宽。</summary>
        public int TileWidth
        {
            get => GetFieldInt("m_tileWidth", 32);
            set => SetFieldInt("m_tileWidth", value);
        }

        /// <summary>单个瓦片纹理高。</summary>
        public int TileHeight
        {
            get => GetFieldInt("m_tileHeight", 32);
            set => SetFieldInt("m_tileHeight", value);
        }

        /// <summary>网格列数。</summary>
        public int GridWidth
        {
            get => GetFieldInt("m_gridWidth", 10);
            set => SetFieldInt("m_gridWidth", value);
        }

        /// <summary>网格行数。</summary>
        public int GridHeight
        {
            get => GetFieldInt("m_gridHeight", 10);
            set => SetFieldInt("m_gridHeight", value);
        }

        /// <summary>每格世界尺寸。</summary>
        public Vector2 TileWorldSize
        {
            get => GetFieldVector2("m_tileWorldSize");
            set => SetFieldVector2("m_tileWorldSize", value);
        }

        /// <summary>行主序瓦片数据。</summary>
        public int[] Tiles
        {
            get => FieldIo.ReadIntArray(ReadFieldJson("m_tiles"));
            set => WriteFieldJson("m_tiles", FieldIo.FormatIntArray(value ?? Array.Empty<int>()));
        }
    }

    /// <summary>UI 画布 —对应 C++ <c>Shit::UICanvas</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiCanvas)]
    public class UICanvas : Component
    {
        /// <summary>构造空句柄。</summary>
        public UICanvas()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UICanvas(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>排序值。</summary>
        public int SortOrder
        {
            get => GetFieldInt("m_sortOrder");
            set => SetFieldInt("m_sortOrder", value);
        }
    }

    /// <summary>UI 变换 —对应 C++ <c>Shit::UITransform</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiTransform)]
    public class UITransform : Component
    {
        /// <summary>构造空句柄。</summary>
        public UITransform()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UITransform(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>锚点最小归一化坐标。</summary>
        public Vector2 AnchorMin
        {
            get => GetFieldVector2("m_anchorMin", new Vector2(0.5f, 0.5f));
            set => SetFieldVector2("m_anchorMin", value);
        }

        /// <summary>锚点最大归一化坐标。</summary>
        public Vector2 AnchorMax
        {
            get => GetFieldVector2("m_anchorMax", new Vector2(0.5f, 0.5f));
            set => SetFieldVector2("m_anchorMax", value);
        }

        /// <summary>轴心。</summary>
        public Vector2 Pivot
        {
            get => GetFieldVector2("m_pivot", new Vector2(0.5f, 0.5f));
            set => SetFieldVector2("m_pivot", value);
        }

        /// <summary>相对锚点偏移。</summary>
        public Vector2 AnchoredPosition
        {
            get => GetFieldVector2("m_anchoredPosition");
            set => SetFieldVector2("m_anchoredPosition", value);
        }

        /// <summary>宽度。</summary>
        public float Width
        {
            get => GetFieldFloat("m_width", 100.0f);
            set => SetFieldFloat("m_width", value);
        }

        /// <summary>高度。</summary>
        public float Height
        {
            get => GetFieldFloat("m_height", 100.0f);
            set => SetFieldFloat("m_height", value);
        }

        /// <summary>渲染层级。</summary>
        public int ZIndex
        {
            get => GetFieldInt("m_zIndex");
            set => SetFieldInt("m_zIndex", value);
        }
    }

    /// <summary>UI 图片 —对应 C++ <c>Shit::UIImage</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiImage)]
    public class UIImage : Component
    {
        /// <summary>构造空句柄。</summary>
        public UIImage()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UIImage(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>颜色（含 alpha）。</summary>
        public Color Color
        {
            get => GetFieldColor("m_color", ShitEngine.Color.White);
            set => SetFieldColor("m_color", value);
        }
    }

    /// <summary>UI 文本 —对应 C++ <c>Shit::UIText</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiText)]
    public class UIText : Component
    {
        /// <summary>文本对齐方式（与 C++ <c>UIText::TextAnchor</c> 数值一致）。</summary>
        public enum TextAnchor
        {
            /// <summary>左对齐。</summary>
            Left = 0,
            /// <summary>居中。</summary>
            Center = 1,
            /// <summary>右对齐。</summary>
            Right = 2,
        }

        /// <summary>构造空句柄。</summary>
        public UIText()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UIText(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>文字内容。</summary>
        public string Text
        {
            get => GetFieldString("m_text");
            set => SetFieldString("m_text", value ?? "");
        }

        /// <summary>字体路径。</summary>
        public string FontPath
        {
            get => GetFieldString("m_fontPath");
            set => SetFieldString("m_fontPath", value ?? "");
        }

        /// <summary>字号。</summary>
        public float FontSize
        {
            get => GetFieldFloat("m_fontSize", 24.0f);
            set => SetFieldFloat("m_fontSize", value);
        }

        /// <summary>文字颜色。</summary>
        public Color Color
        {
            get => GetFieldColor("m_color", ShitEngine.Color.White);
            set => SetFieldColor("m_color", value);
        }

        /// <summary>对齐方式。</summary>
        public TextAnchor Anchor
        {
            get => (TextAnchor)GetFieldInt("m_anchor", (int)TextAnchor.Center);
            set => SetFieldInt("m_anchor", (int)value);
        }
    }

    /// <summary>UI 按钮 —对应 C++ <c>Shit::UIButton</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiButton)]
    public class UIButton : Component
    {
        /// <summary>构造空句柄。</summary>
        public UIButton()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UIButton(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>是否可交互。</summary>
        public bool Interactable
        {
            get => GetFieldBool("m_interactable", true);
            set => SetFieldBool("m_interactable", value);
        }
    }

    /// <summary>文本输入控件公共基类 —对应 C++ <c>Shit::UITextInput</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiTextInput)]
    public class UITextInput : Component
    {
        /// <summary>构造空句柄。</summary>
        public UITextInput()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UITextInput(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>文本内容。</summary>
        public string Text
        {
            get => GetFieldString("m_text");
            set => SetFieldString("m_text", value ?? "");
        }

        /// <summary>占位文字。</summary>
        public string Placeholder
        {
            get => GetFieldString("m_placeholder");
            set => SetFieldString("m_placeholder", value ?? "");
        }

        /// <summary>字体路径。</summary>
        public string FontPath
        {
            get => GetFieldString("m_fontPath");
            set => SetFieldString("m_fontPath", value ?? "");
        }

        /// <summary>字号。</summary>
        public float FontSize
        {
            get => GetFieldFloat("m_fontSize", 24.0f);
            set => SetFieldFloat("m_fontSize", value);
        }

        /// <summary>文字颜色。</summary>
        public Color TextColor
        {
            get => GetFieldColor("m_textColor", ShitEngine.Color.Black);
            set => SetFieldColor("m_textColor", value);
        }

        /// <summary>占位文字颜色。</summary>
        public Color PlaceholderColor
        {
            get => GetFieldColor("m_placeholderColor");
            set => SetFieldColor("m_placeholderColor", value);
        }

        /// <summary>光标颜色。</summary>
        public Color CursorColor
        {
            get => GetFieldColor("m_cursorColor");
            set => SetFieldColor("m_cursorColor", value);
        }

        /// <summary>选区颜色。</summary>
        public Color SelectionColor
        {
            get => GetFieldColor("m_selectionColor");
            set => SetFieldColor("m_selectionColor", value);
        }
    }

    /// <summary>单行文本输入框 —对应 C++ <c>Shit::UITextBox</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiTextBox)]
    public class UITextBox : UITextInput
    {
        /// <summary>构造空句柄。</summary>
        public UITextBox()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UITextBox(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>最大字符数（0 = 不限）。</summary>
        public int CharacterLimit
        {
            get => GetFieldInt("m_characterLimit");
            set => SetFieldInt("m_characterLimit", value);
        }
    }

    /// <summary>多行文本输入区域 —对应 C++ <c>Shit::UITextArea</c>。</summary>
    [NativeComponent(BuiltInComponentNames.UiTextArea)]
    public class UITextArea : UITextInput
    {
        /// <summary>构造空句柄。</summary>
        public UITextArea()
        {
        }

        /// <summary>用组件句柄构造。</summary>
        public UITextArea(ulong uuid)
            : base(uuid)
        {
        }
    }
}
