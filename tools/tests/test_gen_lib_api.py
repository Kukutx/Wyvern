"""tools/gen_lib_api.py 的测试。"""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(TOOLS))  # gen_lib_api 会 import 同目录的 check_libraries
spec = importlib.util.spec_from_file_location("gen_lib_api", TOOLS / "gen_lib_api.py")
gen = importlib.util.module_from_spec(spec)
sys.modules["gen_lib_api"] = gen  # dataclass 需要能在 sys.modules 里找到所属模块
assert spec.loader is not None
spec.loader.exec_module(gen)

UMBRELLA = """#pragma once
// Demo 库。
//
//   纯逻辑
//     demo_math.h   加减乘除
//   硬件
//     demo_hw.h     引脚

#include "demo_math.h"
#include "demo_hw.h"
"""

MATH = """#pragma once
// 数学小工具。
// 第二行接着第一行。
//
//   demo::Adder a;
//   a.add(1);
//
// 说明：
//   - 第一项
//     第一项的续行
//   - 第二项

#include <stdint.h>

namespace demo {

// 累加器
// 第二行
//
//   demo::Adder a(1);
//   a.add(2);
//
// 示例后面的说明。
class Adder {
 public:
  explicit Adder(int start = 0) : sum_(start) {}

  // 加上 x，返回新的和
  int add(int x) {
    sum_ += x;
    return sum_;
  }
  int sum() const { return sum_; }  // 当前的和
  static const int kMax = 100;
  Adder(const Adder&) = delete;
  Adder& operator=(const Adder&) = delete;

  enum Mode : uint8_t {
    Fast,  // 快
    Slow,
  };

 private:
  void hidden() {}
  int sum_;
};

struct Point {
  int x;  // 横坐标
  int y;
};

// 两倍
template <class T>
T twice(T v) {
  return v * 2;
}

enum class Color : uint8_t { Red, Green };

const int kLimit = 3;  // 上限

namespace detail {
inline int secret() { return 42; }
}  // namespace detail

}  // namespace demo
"""

HW = """#pragma once
// 硬件部分。

namespace demo {
inline int portable() { return 0; }
#if defined(ARDUINO)
// 读引脚
inline int readPin(int pin) { return pin; }
#endif
}  // namespace demo
"""


def make_lib(root: Path, headers: dict[str, str] | None = None) -> Path:
    lib = root / "Demo"
    (lib / "src").mkdir(parents=True)
    (lib / "library.properties").write_text("name=Demo\nversion=1.0.0\nincludes=Demo.h\n", encoding="utf-8")
    files = {"Demo.h": UMBRELLA, "demo_math.h": MATH, "demo_hw.h": HW, **(headers or {})}
    for name, text in files.items():
        (lib / "src" / name).write_text(text, encoding="utf-8")
    (lib / "examples" / "Blink").mkdir(parents=True)
    (lib / "README.md").write_text("`demo_math.h`、`demo_hw.h`；示例 `Blink`\n", encoding="utf-8")
    return lib


def test_repo_api_docs_are_current():
    assert gen.main(["--check"]) == 0


def test_renders_public_api_with_comments(tmp_path):
    text, problems = gen.render(make_lib(tmp_path))
    assert problems == []
    assert "数学小工具。第二行接着第一行。" in text
    assert "```cpp\ndemo::Adder a;\na.add(1);\n```" in text
    assert "- 第一项第一项的续行" in text
    adder_doc = "累加器第二行\n\n```cpp\ndemo::Adder a(1);\na.add(2);\n```\n\n示例后面的说明。"
    assert f"### `class Adder`\n\n{adder_doc}\n\n" in text  # 类的说明可以带示例代码
    assert "- `explicit Adder(int start = 0)`" in text  # 初始化列表去掉
    assert "- `int add(int x)`：加上 x，返回新的和" in text
    assert "- `int sum() const`：当前的和" in text
    assert "- `static const int kMax = 100`" in text
    assert "- `Fast`：快" in text
    assert "- `int x`：横坐标" in text
    assert "- `template <class T> T twice(T v)`：两倍" in text
    assert "- `Red`" in text and "- `Green`" in text
    assert "- `const int kLimit = 3`：上限" in text
    assert "hidden" not in text  # private
    assert "Adder(const Adder&)" not in text and "operator=" not in text  # = delete
    assert "secret" not in text  # namespace detail
    assert "- `inline int readPin(int pin)`（需要 Arduino）：读引脚" in text
    assert "- `inline int portable()`\n" in text
    assert text.index("## demo_math.h") < text.index("## demo_hw.h")  # 按模块表的顺序


def test_reports_header_missing_from_table_and_includes(tmp_path):
    lib = make_lib(tmp_path, {"demo_new.h": "#pragma once\n// 新模块。\nnamespace demo {\ninline void f() {}\n}\n"})
    _, problems = gen.render(lib)
    assert any("模块表里没有 demo_new.h" in p for p in problems)
    assert any("没有 #include demo_new.h" in p for p in problems)


def test_reports_header_and_example_missing_from_readme(tmp_path):
    lib = make_lib(tmp_path)
    (lib / "examples" / "Fade").mkdir()
    (lib / "README.md").write_text("`demo_math.h`；示例 `Blink`\n", encoding="utf-8")
    _, problems = gen.render(lib)
    assert problems == ["README.md 没有提到 `demo_hw.h`", "README.md 没有提到示例 `Fade`"]


def test_internal_header_is_not_required(tmp_path):
    internal = "#pragma once\n// 内部。\nnamespace demo {\nnamespace detail {\ninline void g() {}\n}\n}\n"
    _, problems = gen.render(make_lib(tmp_path, {"demo_internal.h": internal}))
    assert problems == []


def test_check_mode(tmp_path):
    lib = make_lib(tmp_path)
    assert gen.main([str(lib), "--check"]) == 1  # 还没有 API.md
    assert gen.main([str(lib)]) == 0
    assert gen.main([str(lib), "--check"]) == 0
    (lib / "src" / "demo_hw.h").write_text(HW.replace("读引脚", "读一个引脚"), encoding="utf-8")
    assert gen.main([str(lib), "--check"]) == 1  # 注释改了，文档过期


STANDALONE_UMBRELLA = UMBRELLA.replace(
    "//     demo_hw.h     引脚\n",
    "//     demo_hw.h     引脚\n//   单独包含（只能被一个源文件包含）\n//     demo_ota.h    无线升级\n",
)

OTA = """#pragma once
// 无线升级。

namespace demo {
namespace ota {
// 口令退避
class Backoff {
 public:
  bool locked() const { return false; }
};
namespace detail {
inline int state() { return 0; }
}  // namespace detail
inline bool begin() { return detail::state() == 0; }
}  // namespace ota
}  // namespace demo
"""


def test_standalone_header_is_documented_but_not_included(tmp_path):
    lib = make_lib(tmp_path, {"Demo.h": STANDALONE_UMBRELLA, "demo_ota.h": OTA})
    (lib / "README.md").write_text("`demo_math.h`、`demo_hw.h`、`demo_ota.h`；示例 `Blink`\n", encoding="utf-8")
    text, problems = gen.render(lib)
    assert problems == []
    assert "即可全部使用（模块表里“单独包含”的头文件除外）" in text
    assert "## demo_ota.h\n\n不在 Demo.h 里，用到时单独 `#include <demo_ota.h>`。" in text
    assert "以下在命名空间 `demo::ota::` 里：\n\n### `class Backoff`" in text
    assert "- `inline bool begin()`" in text
    assert "state" not in text  # ota 里的 namespace detail 也不进文档
    assert "以下在命名空间 `demo::` 里" not in text  # 根命名空间不用注明


def test_standalone_header_must_not_be_included(tmp_path):
    umbrella = STANDALONE_UMBRELLA + '#include "demo_ota.h"\n'
    lib = make_lib(tmp_path, {"Demo.h": umbrella, "demo_ota.h": OTA})
    (lib / "README.md").write_text("`demo_math.h`、`demo_hw.h`、`demo_ota.h`；示例 `Blink`\n", encoding="utf-8")
    _, problems = gen.render(lib)
    assert problems == ["Demo.h 不该 #include demo_ota.h（模块表里它在“单独包含”一组）"]


def test_intro_lists_continuations_and_nesting():
    comment = [
        "// 模块说明。",
        "//",
        "// - 第一项",
        "//   第一项的续行",
        "// - 各平台：",
        "//   - AVR：第一句",
        "//     接着说",
        "//   - ESP32",
        "// 列表后面的段落。",
        "//",
        "// - 列表项",
        "//",
        "//   code();",
    ]
    assert gen.intro_markdown(comment) == [
        "模块说明。",
        "",
        "- 第一项第一项的续行",
        "- 各平台：",
        "  - AVR：第一句接着说",
        "  - ESP32",
        "",
        "列表后面的段落。",
        "",
        "- 列表项",
        "",
        "```cpp",
        "code();",
        "```",
    ]
