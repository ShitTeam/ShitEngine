using Xunit;

// 托管侧的门面是**进程级静态状态**（ScriptHost 一个世界里只有一组后端），
// 这与 C++ 侧 EngineContext 的「一次 setCurrent 换整组子系统」同构。
// 因此测试不能并行：一个用例 Attach 假世界、另一个用例 Dispose 时 Detach，
// 会让第三个用例在「已卸载」状态下访问门面——那正是本 SDK 刻意要报错的状态，
// 但并发导致的报错与用例本身的语义无关，只会变成偶发红。
[assembly: CollectionBehavior(DisableTestParallelization = true)]
