using System;

using ShitEngine;
using ShitEngine.Reflection;

namespace SampleGame
{
    /// <summary>
    /// 运行时包装 API 探针 ——验证 managed SDK 的组件包装 / 字段属性 JSON 通道 /
    /// 层级 API 在真实宿主 + 真实 ShitEngine.dll 进程内确实贯通。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 单元测试用 <c>FakeWorld</c> 只证明「托管包装层调了后端」；本探针在真实 CLR +
    /// 真实引擎里跑，走 <c>NativeWorldBackend → ShitApiTable → ShitEngine.dll</c>
    /// 的完整链路。若 C ABI 追加函数漏接、字段名对不上或顺序错位，这里会失败。
    /// </para>
    /// <para>
    /// 断言结果汇总在 <see cref="Report"/>（空字符串 = 全部通过）与
    /// <see cref="Passed"/>（通过条数，由 C++ 测试核对总数）。
    /// </para>
    /// </remarks>
    [ScriptComponent(DisplayName = "运行时包装探针", Category = "测试")]
    public sealed class NativeProbe : ScriptBehaviour
    {
        /// <summary>失败项（以分号分隔）；全通过时为空字符串。</summary>
        [Export(DisplayName = "失败项")]
        public string Report { get; set; } = "";

        /// <summary>通过的断言数量。</summary>
        [Export(DisplayName = "通过数")]
        public int Passed { get; set; }

        /// <inheritdoc />
        public override void OnStart()
        {
            Report = "";
            Passed = 0;

            SpriteRenderer? sprite = GameObject.AddComponent<SpriteRenderer>();
            Check(sprite is not null, "add-sprite");
            if (sprite is not null)
            {
                sprite.TexturePath = "art/e2e_probe.png";
                sprite.Flipped = true;
                sprite.SourceRectX = 12f;
                sprite.ZIndex = 7;

                Check(sprite.TexturePath == "art/e2e_probe.png", "sprite-path");
                Check(sprite.Flipped, "sprite-flipped");
                Check(MathF.Abs(sprite.SourceRectX - 12f) < 0.001f, "sprite-rect");
                Check(sprite.ZIndex == 7, "sprite-zindex");
                Check(sprite.TypeName == "SpriteRenderer", "sprite-typename");
                Check(GameObject.HasComponent<SpriteRenderer>(), "sprite-has");
            }

            Camera? camera = GameObject.AddComponent<Camera>();
            Check(camera is not null, "add-camera");
            if (camera is not null)
            {
                camera.Zoom = 2.5f;
                camera.Priority = 4;
                camera.WorldSize = new Vector2(640f, 360f);

                Check(MathF.Abs(camera.Zoom - 2.5f) < 0.001f, "camera-zoom");
                Check(camera.Priority == 4, "camera-priority");
                Check(MathF.Abs(camera.WorldSize.X - 640f) < 0.001f &&
                      MathF.Abs(camera.WorldSize.Y - 360f) < 0.001f, "camera-worldsize");
            }

            RigidBody2D? body = GameObject.AddComponent<RigidBody2D>();
            Check(body is not null, "add-rigidbody");
            if (body is not null)
            {
                body.Type = RigidBody2D.BodyType.Dynamic;
                body.GravityScale = 0.5f;

                Check(body.Type == RigidBody2D.BodyType.Dynamic, "body-type");
                Check(MathF.Abs(body.GravityScale - 0.5f) < 0.001f, "body-gravity");
            }

            GameObject child = Scene.CreateGameObject("NativeProbeChild");
            Check(child.IsValid, "hierarchy-create");
            child.SetParent(GameObject);
            Check(child.Parent.Handle == GameObject.Handle, "hierarchy-parent");

            bool foundChild = false;
            foreach (GameObject c in GameObject.Children)
            {
                if (c.Handle == child.Handle) foundChild = true;
            }
            Check(foundChild, "hierarchy-children");

            child.SetParent(null);
            Check(!child.Parent.IsValid, "hierarchy-detach");

            if (Report.Length == 0) Report = "OK";
        }

        private void Check(bool condition, string name)
        {
            if (condition)
            {
                ++Passed;
            }
            else
            {
                Report = Report.Length == 0 ? name : Report + ";" + name;
            }
        }
    }
}
