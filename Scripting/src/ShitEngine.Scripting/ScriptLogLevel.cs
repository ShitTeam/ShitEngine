namespace ShitEngine
{
    /// <summary>日志等级 —— 与 C++ <c>spdlog</c> 的六个等级对齐（<c>ST_INFO</c> / <c>ST_WARN</c> ...）。</summary>
    /// <remarks>
    /// 数值顺序与 spdlog 的 <c>level::level_enum</c> 一致，宿主可直接转交。
    /// </remarks>
    public enum ScriptLogLevel
    {
        /// <summary>最细粒度追踪（<c>ST_TRACE</c>）。</summary>
        Trace = 0,

        /// <summary>调试信息（<c>ST_DEBUG</c>）。</summary>
        Debug = 1,

        /// <summary>普通信息（<c>ST_INFO</c>）。</summary>
        Info = 2,

        /// <summary>警告（<c>ST_WARN</c>）——非致命降级。</summary>
        Warning = 3,

        /// <summary>错误（<c>ST_ERROR</c>）——功能失败但进程可继续。</summary>
        Error = 4,

        /// <summary>致命（<c>ST_CRITICAL</c>）。</summary>
        Critical = 5,
    }
}
