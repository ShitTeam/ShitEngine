using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Runtime.Loader;

using ShitEngine.Reflection;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// 可卸载的脚本程序集加载上下文 —— 热重载的地基（阶段 3.5）。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么必须 collectible。</b> 普通的 <see cref="AssemblyLoadContext"/>
    /// 一旦加载程序集就永远不能卸载 —— 热重载几次之后内存里堆着 N 份旧代码，
    /// 而旧代码里的静态字段、事件订阅全都还活着。<c>collectible: true</c> 让
    /// <see cref="AssemblyLoadContext.Unload"/> 能真正回收，前提是**没有任何
    /// 外部引用**指向那个上下文里的对象（这就是 <see cref="ScriptInstanceTable"/>
    /// 必须在卸载前 <c>Clear</c> 的原因）。
    /// </para>
    /// <para>
    /// <b>为什么 <c>ShitEngine.Scripting</c> 必须走"共享"分支而不是被重复加载。</b>
    /// 脚本程序集引用 <c>ShitEngine.Scripting.dll</c>（<c>ScriptBehaviour</c> 等）。
    /// 若把它也加载进 collectible 上下文，那么每个热重载周期都会得到一份
    /// **新的 <c>ScriptBehaviour</c> 类型**，而宿主侧的 <c>typeof(ScriptBehaviour)</c>
    /// 是默认上下文里的那个 —— <c>IsAssignableFrom</c> 全部返回 false，
    /// 脚本类型一个都扫不出来。症状是"热重载之后脚本全消失"，且没有报错。
    /// 因此共享程序集一律回退到默认上下文。
    /// </para>
    /// </remarks>
    internal sealed class ScriptLoadContext : AssemblyLoadContext
    {
        private readonly string _baseDirectory;

        /// <summary>
        /// 必须共享（**绝不重复加载**）的程序集名。
        /// </summary>
        /// <remarks>
        /// <para>
        /// 判断依据：这些程序集里的**类型会跨边界使用**（宿主把
        /// <c>ScriptBehaviour</c> 当基类、把 <c>FieldValue</c> 当数据载体）。
        /// 一旦它们被重复加载，类型身份就分裂了 ——
        /// <c>typeof(ScriptBehaviour).IsAssignableFrom(scriptType)</c> 返回 false，
        /// 于是**所有脚本类型都扫不出来**，而没有任何报错。
        /// </para>
        /// <para>
        /// <b>怎么做到"共享"而不重复加载。</b> 这两条路都不行：
        /// <list type="bullet">
        /// <item>返回 <see langword="null"/> 交给默认上下文 —— 默认上下文只探测
        /// exe 目录与 deps.json，而宿主是被原生 <c>LoadLibrary</c> 拉起来的、
        /// 没有 deps.json 参与，所以**找不到**（实测报
        /// "Could not load file or assembly 'ShitEngine.Scripting'"）；</item>
        /// <item><c>Default.LoadFromAssemblyName</c> —— 同样失败，原因相同。</item>
        /// </list>
        /// 因此只能**按路径加载**，但必须保证全进程只加载一次。用
        /// <see cref="s_sharedAssemblies"/> 做进程级缓存：第一次从宿主自己
        /// 的目录加载，之后复用同一份。
        /// </para>
        /// </remarks>
        private static readonly HashSet<string> SharedAssemblies = new(StringComparer.OrdinalIgnoreCase)
        {
            "ShitEngine.Scripting",
            "ShitScriptHost.Managed",
        };

        /// <summary>
        /// 已加载的共享程序集缓存（程序集名 → Assembly）。
        /// </summary>
        /// <remarks>
        /// 进程级静态：**刻意跨 ALC 存活**。热重载时新建的 collectible 上下文
        /// 必须拿到与上一轮**同一份** <c>ShitEngine.Scripting</c>，
        /// 否则脚本类型的基类身份又分裂一次（热重载后脚本全消失）。
        /// 这也是它不能放进 <see cref="ScriptLoadContext"/> 的原因。
        /// </remarks>
        private static readonly Dictionary<string, Assembly> s_sharedAssemblies =
            new(StringComparer.OrdinalIgnoreCase);

        /// <summary>共享程序集的查找目录（宿主 DLL 所在目录，首次使用时固定）。</summary>
        private static string s_sharedDirectory = "";

        /// <summary>
        /// 取共享程序集（首次按路径加载，之后复用）。
        /// </summary>
        /// <param name="assemblyName">程序集名。</param>
        /// <param name="fallbackDirectory">查找目录（宿主目录）。</param>
        /// <returns>找不到返回 <see langword="null"/>。</returns>
        internal static Assembly? LoadShared(string assemblyName, string fallbackDirectory)
        {
            lock (s_sharedAssemblies)
            {
                if (s_sharedAssemblies.TryGetValue(assemblyName, out Assembly? cached))
                {
                    return cached;
                }

                // **优先用已经在进程里的那一份**：`AppDomain.CurrentDomain.GetAssemblies()`
                // 里已经有 ShitEngine.Scripting（宿主自己就引用了它）。
                //
                // 这一步是关键，不是优化。早先用 `Assembly.LoadFrom(path)` 直接
                // 按路径加载，结果加载了**第二份**副本 —— 于是脚本里的
                // `SamplePlayer : ScriptBehaviour` 的基类来自那份新副本，而
                // 宿主的 `typeof(ScriptBehaviour)` 来自第一份，
                // `IsAssignableFrom` 返回 **false**，所有脚本类型都扫不出来。
                // 症状是"程序集加载成功、3 个类型、0 个被识别"，且没有任何报错。
                foreach (Assembly loaded in AppDomain.CurrentDomain.GetAssemblies())
                {
                    if (string.Equals(loaded.GetName().Name, assemblyName, StringComparison.OrdinalIgnoreCase))
                    {
                        s_sharedAssemblies[assemblyName] = loaded;
                        return loaded;
                    }
                }

                // 进程里没有：按路径加载（此时不会重复）
                string? dir = s_sharedDirectory;
                if (string.IsNullOrEmpty(dir)) dir = fallbackDirectory;

                foreach (string candidate in new[]
                         {
                             Path.Combine(dir, assemblyName + ".dll"),
                             Path.Combine(fallbackDirectory, assemblyName + ".dll"),
                         })
                {
                    if (!File.Exists(candidate)) continue;
                    try
                    {
                        Assembly loaded = Assembly.LoadFrom(candidate);
                        s_sharedAssemblies[assemblyName] = loaded;
                        return loaded;
                    }
                    catch (Exception ex) when (ex is BadImageFormatException or FileLoadException
                                                  or IOException)
                    {
                        continue;   // 换下一个候选
                    }
                }

                return null;
            }
        }

        /// <summary>固定共享程序集的查找目录（宿主初始化时调一次）。</summary>
        internal static void SetSharedDirectory(string directory)
        {
            lock (s_sharedAssemblies)
            {
                if (string.IsNullOrEmpty(s_sharedDirectory))
                {
                    s_sharedDirectory = directory;
                }
            }
        }

        internal ScriptLoadContext(string name, string baseDirectory)
            : base(name, isCollectible: true)
        {
            _baseDirectory = baseDirectory;
        }

        /// <inheritdoc />
        protected override Assembly? Load(AssemblyName assemblyName)
        {
            // 共享程序集：必须**用宿主那一份**（见 SharedAssemblies 的说明）。
            if (assemblyName.Name is not null && SharedAssemblies.Contains(assemblyName.Name))
            {
                Assembly? shared = LoadShared(assemblyName.Name, _baseDirectory);
                if (shared is not null) return shared;
                // 真找不到就往下走（按脚本目录找），最后交给默认上下文
            }

            // 脚本程序集旁边的依赖（第三方库、同项目的其他程序集）从脚本目录加载，
            // 而不是从宿主的目录 —— 否则脚本的私有依赖会被宿主的同名程序集顶替。
            string candidate = Path.Combine(_baseDirectory, assemblyName.Name + ".dll");
            if (File.Exists(candidate))
            {
                return LoadFromAssemblyPath(candidate);
            }

            // 找不到就交给默认上下文（框架程序集：System.* 等）
            return null;
        }

        /// <inheritdoc />
        protected override IntPtr LoadUnmanagedDll(string unmanagedDllName)
        {
            // 脚本可能 P/Invoke 原生库。优先在脚本目录找，找不到交回默认解析
            //（那会走系统的 DLL 搜索路径）。
            string candidate = Path.Combine(_baseDirectory, unmanagedDllName);
            if (File.Exists(candidate)) return LoadUnmanagedDllFromPath(candidate);
            if (File.Exists(candidate + ".dll")) return LoadUnmanagedDllFromPath(candidate + ".dll");
            return IntPtr.Zero;
        }
    }

    /// <summary>
    /// 脚本类型注册表 —— 扫描程序集、产出引擎可用的类型描述符。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 这是 <c>ExportScanner</c> 的调用者，也是 <c>ShitScriptHostApi.h</c> 里
    /// <c>Host_GetTypeCount</c> / <c>Host_GetTypeDescriptor</c> 的数据源。
    /// 引擎侧 <c>ScriptBridge::registerManagedTypes</c> 把描述符翻译成
    /// <c>TypeInfo</c> 注册进 <c>TypeRegistry</c>。
    /// </para>
    /// <para>
    /// <b>扫描是显式且可重复的</b>（<see cref="ExportScanner"/> 的设计）：
    /// 不依赖静态构造、不扫全程序集之外的任何东西。热重载后调
    /// <see cref="Rebuild"/> 就得到一份全新的表。
    /// </para>
    /// </remarks>
    internal sealed class ScriptTypeRegistry
    {
        private readonly List<ScriptTypeEntry> _types = new();
        private ScriptLoadContext? _context;
        private Assembly? _assembly;

        /// <summary>已加载的脚本程序集（诊断用；可能为 <see langword="null"/>）。</summary>
        internal Assembly? Assembly => _assembly;

        /// <summary>已注册类型数。</summary>
        internal int Count => _types.Count;

        /// <summary>按枚举下标取类型；越界返回 <see langword="null"/>。</summary>
        internal ScriptTypeEntry? Get(int index) =>
            index >= 0 && index < _types.Count ? _types[index] : null;

        /// <summary>全部已注册类型（只读视图）。</summary>
        internal IReadOnlyList<ScriptTypeEntry> Types => _types;

        /// <summary>
        /// 加载脚本程序集并重建类型表。
        /// </summary>
        /// <param name="assemblyPath">脚本程序集绝对路径。</param>
        /// <param name="error">失败原因。</param>
        /// <returns>成功返回 <see langword="true"/>。</returns>
        internal bool Rebuild(string assemblyPath, out string error)
        {
            error = "";
            if (string.IsNullOrEmpty(assemblyPath) || !File.Exists(assemblyPath))
            {
                error = $"脚本程序集不存在：{assemblyPath}";
                return false;
            }

            // **必须先转绝对路径**：`AssemblyLoadContext.LoadFromAssemblyPath`
            // 明确要求绝对路径，传相对路径会抛 ArgumentException
            //（"The path must be absolute"）。而引擎侧传的往往是相对路径
            //（config.json 里就是相对的），所以这一步不是可选的。
            //
            // 早先漏了它，症状是 `Host_Reload` 直接返回 0、类型数 0，
            // 而引擎日志里只有一句"加载脚本程序集失败"—— 没有堆栈、没有路径，
            // 排查时完全看不出问题出在"相对路径"上。
            string fullPath;
            try
            {
                fullPath = Path.GetFullPath(assemblyPath);
            }
            catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException)
            {
                error = $"脚本程序集路径非法：{assemblyPath}（{ex.Message}）";
                return false;
            }

            // 卸载旧上下文（热重载路径）。注意：卸载是**异步**的 ——
            // 真正的回收要等 GC，但类型表已经清空，所以新表立刻可用。
            // 这里不主动 GC.WaitForPendingFinalizers：那会让热重载卡住几百毫秒，
            // 而用户按 Ctrl+B 时看到的是"编辑器卡了一下"。回收交给 GC 自己。
            Unload();

            string directory = Path.GetDirectoryName(fullPath) ?? ".";
            _context = new ScriptLoadContext($"ShitScripts_{Guid.NewGuid():N}", directory);

            try
            {
                // **从字节流加载，而不是 LoadFromAssemblyPath**：
                // Windows 上 LoadFromAssemblyPath 以内存映射方式打开脚本程序集，
                // 会一直**锁住**该文件直到 ALC 被 GC 回收（`Unload()` 是异步的、
                // 时间不确定）。而编辑器 Ctrl+B 的流程是「先 dotnet build（要覆盖
                // bin/<Name>Scripts.dll）→ 再 Host_Reload」，于是输出文件被编辑器
                // 自己锁着 → MSB3021/MSB3027「文件正由另一进程使用」——
                // 改了代码之后第一次真实重新编译就构建失败（源码没变的增量构建
                // 因为跳过复制而看不出问题）。
                // LoadFromStream 把映像读进内存，文件句柄随即关闭，bin 下的 DLL
                // 随时可被下一次构建覆盖；依赖解析仍走 _baseDirectory。
                byte[] image = File.ReadAllBytes(fullPath);
                string pdbPath = Path.ChangeExtension(fullPath, ".pdb");
                using var imageStream = new MemoryStream(image, writable: false);
                if (File.Exists(pdbPath))
                {
                    // 带 PDB：脚本异常堆栈保留行号（LoadFromStream 的重载支持符号流）
                    using var symbolStream = new MemoryStream(File.ReadAllBytes(pdbPath), writable: false);
                    _assembly = _context.LoadFromStream(imageStream, symbolStream);
                }
                else
                {
                    _assembly = _context.LoadFromStream(imageStream);
                }
            }
            catch (Exception ex) when (ex is BadImageFormatException or FileLoadException
                                          or IOException or UnauthorizedAccessException
                                          or ArgumentException)
            {
                // 捕获**具体**异常类型而不是 Exception：这些都是"程序集坏了/
                // 被占用/格式不对/路径非法"的可恢复情形。其它异常（OOM、栈溢出）
                // 不该被吞掉——那时进程已经不可信。
                error = $"加载脚本程序集失败（{fullPath}）：{ex.GetType().Name}: {ex.Message}";
                Unload();
                return false;
            }

            _types.Clear();
            try
            {
                // 扫描全程序集：条件与 ExportScanner.IsScriptComponent 一致
                //（ScriptBehaviour 派生 + 非抽象 + 非泛型开放 + 带 [ScriptComponent]）。
                var scanNotes = new System.Text.StringBuilder();
                int typeTotal = 0;
                foreach (Type type in _assembly.GetTypes())
                {
                    ++typeTotal;
                    if (!ExportScanner.IsScriptComponent(type))
                    {
                        // 诊断：类型存在但没被认成脚本组件。最常见的原因是
                        // 它继承的 `ScriptBehaviour` 来自**另一个** ALC
                        //（类型身份分裂），此时 IsAssignableFrom 返回 false 且
                        // 完全没有报错 —— 症状就是"脚本类型数为 0"。
                        bool derives = typeof(ScriptBehaviour).IsAssignableFrom(type);
                        bool hasAttr = Attribute.IsDefined(type, typeof(ScriptComponentAttribute), false);
                        if (!derives || !hasAttr)
                        {
                            scanNotes.Append($"{type.Name}: 派生={derives} 特性={hasAttr} 基类={type.BaseType?.FullName}; ");
                        }

                        continue;
                    }

                    ScriptTypeDescriptor descriptor = ExportScanner.Scan(type);
                    _types.Add(new ScriptTypeEntry(_types.Count, descriptor));
                }

                if (_types.Count == 0)
                {
                    // 0 个类型是**失败**，不是"成功但为空"。
                    //
                    // 理由：走到这里说明程序集已成功加载，那么它里面
                    // 一个脚本组件都没有，只可能是三种情况之一 ——
                    //   ① 程序集路径指错了（指到了别的库）；
                    //   ② 用户忘了给类加 [ScriptComponent]；
                    //   ③ ScriptBehaviour 的类型身份分裂了（ALC 问题）。
                    // 三种都需要人看一眼。若返回 true，引擎会以为"加载成功、
                    // 只是这个项目没写脚本"，于是用户看到的是"脚本挂不上"
                    // 而没有任何线索 —— 这正是本阶段反复踩的那类静默失败。
                    //
                    // 空程序集（真的没写脚本）的正确表达是**不传路径**，
                    // 而不是传一个路径然后期望 0 个类型。
                    error = $"程序集 {Path.GetFileName(fullPath)} 有 {typeTotal} 个类型，" +
                            $"但没有一个被识别为脚本组件。{scanNotes}";
                    return false;
                }
            }
            catch (ReflectionTypeLoadException ex)
            {
                // 部分类型加载失败（缺依赖）时，仍保留加载成功的那些 ——
                // 全部丢弃会让"一个脚本引用了缺失的库"导致整个脚本系统不可用。
                var loaderMessages = new System.Text.StringBuilder();
                foreach (Exception? loaderEx in ex.LoaderExceptions)
                {
                    if (loaderEx is not null) loaderMessages.Append(loaderEx.Message).Append(" | ");
                }

                foreach (Type? type in ex.Types)
                {
                    if (type is null) continue;
                    if (!ExportScanner.IsScriptComponent(type)) continue;
                    try
                    {
                        _types.Add(new ScriptTypeEntry(_types.Count, ExportScanner.Scan(type)));
                    }
                    catch (Exception scanEx) when (scanEx is ArgumentException or TypeLoadException)
                    {
                        // 单个类型扫描失败不阻断其余类型
                    }
                }

                error = $"部分类型加载失败：{loaderMessages}";
                // 有类型扫出来就算成功（error 只作为警告信息）
                return _types.Count > 0;
            }

            return true;
        }

        /// <summary>卸载脚本程序集（类型表一并清空）。</summary>
        internal void Unload()
        {
            _types.Clear();
            _assembly = null;

            if (_context is not null)
            {
                try
                {
                    _context.Unload();
                }
                catch (InvalidOperationException)
                {
                    // 上下文已在卸载中/已卸载：幂等，忽略
                }

                _context = null;
            }
        }
    }
}
