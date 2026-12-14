# Quirewise PDF Dart 绑定

[English](README.md) · 简体中文

使用 Dart 3.11 或更高版本打开 PDF、读取页面信息、目录和文本，以及渲染 RGBA 位图。无需 Flutter。每个文档实例仅在一个 isolate 中使用，用完后调用 `close()`。

从[对应的原生版本](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/native-v0.2.5)下载 Windows x64 的 `quirewise.dll` 或 Linux x64 的 `libquirewise.so`。按 `SHA256SUMS` 核验后放到可执行文件旁，或将 `QUIREWISE_DLL` 设置为绝对路径。Dart 包版本跟随 SDK 接口，使用同一 `native-v` 标签选择经过配套测试的绑定和动态库。

```yaml
dependencies:
  quirewise_pdf:
    git:
      url: https://github.com/Quirewise/quirewise-pdf-sdk.git
      ref: native-v0.2.5
      path: bindings/dart
```

```dart
import 'package:quirewise_pdf/quirewise_pdf.dart';

Future<int> pageCount(String path) async {
  final pdf = QuirewiseDocumentSource();
  try {
    return (await pdf.open(path)).pageCount;
  } finally {
    await pdf.close();
  }
}
```

## 构建与验证

在 Linux 上准备 Git、CMake 3.21+、Ninja、C 编译器、Python 3.10+ 和 Dart。从 SDK 根目录运行以下命令，构建使用当前 SDK 和[锁定的依赖](../../native/sources.lock.json)。Windows 使用 x64 MSVC 环境和 clang-cl，动态库路径换成 `dist/quirewise.dll`，详见[双平台测试](../../.github/workflows/native.yml)。

```sh
python native/tools/clone_quirewise.py
python native/tools/build_native.py
python native/tools/verify_native.py dist/libquirewise.so --fixture build/smoke.pdf
export QUIREWISE_DLL="$PWD/dist/libquirewise.so"
export QUIREWISE_TEST_PDF="$PWD/build/smoke.pdf"
cd bindings/dart
dart pub get
dart analyze
dart test
```
