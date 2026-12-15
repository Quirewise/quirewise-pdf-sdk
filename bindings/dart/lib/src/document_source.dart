import 'dart:typed_data';

import 'outline.dart';

/// 引擎错误码。与 `QwvStatus` 一一对应，**顺序不可变**：
/// Dart 侧按整数映射，重排会静默错位。
enum EngineErrorCode {
  ok,
  argument,
  io,
  format,
  locked,
  wrongPassword,
  unsupported,
  limit,
  canceled,
  truncated,
  internal,
}

/// Independent document encryption fact.  Unknown is used when the loaded
/// native library predates the security query; it is not "not encrypted".
enum DocumentEncryption { unknown, none, encrypted }

/// Current unlock state of the handle.
enum DocumentLockState { unknown, unlocked, locked, wrongPassword }

/// Effective print permission of the current session.  Unknown must not be
/// treated as allowed.  ReducedQuality permits only a low-quality print path;
/// a consumer that cannot enforce that limit must refuse to print.
enum DocumentPrintPermission { unknown, allowed, reducedQuality, denied }

/// Who authenticated the current session.  None covers an unencrypted
/// document and a locked or wrong-password handle.
enum DocumentSession { unknown, none, user, owner }

/// Encryption facts and effective permissions of an opened document.
class DocumentSecurity {
  const DocumentSecurity({
    this.encryption = DocumentEncryption.unknown,
    this.lockState = DocumentLockState.unknown,
    this.printPermission = DocumentPrintPermission.unknown,
    this.session = DocumentSession.unknown,
  });

  final DocumentEncryption encryption;
  final DocumentLockState lockState;
  final DocumentPrintPermission printPermission;
  final DocumentSession session;

  @override
  String toString() =>
      'DocumentSecurity(encryption: ${encryption.name}, '
      'lockState: ${lockState.name}, '
      'printPermission: ${printPermission.name}, '
      'session: ${session.name})';
}

/// 引擎抛出的唯一异常类型。
class EngineException implements Exception {
  EngineException(this.code, this.message, {this.page});

  final EngineErrorCode code;
  final String message;
  final int? page;

  @override
  String toString() => 'EngineException(${code.name}): $message';
}

/// 单页几何。
///
/// 约定与 Quirewise 视图 ABI 一致：单位 pt，原点在裁剪后页面的左上角，
/// y 轴向下；[width]/[height] 是**已应用裁剪与旋转**后的显示尺寸。
class PageInfo {
  const PageInfo({
    required this.index,
    required this.width,
    required this.height,
    required this.rotation,
    this.hasText = false,
    this.hasTransparency = false,
  });

  final int index;
  final double width;
  final double height;

  /// 原始旋转角：0 / 90 / 180 / 270（不做归一化）。
  final int rotation;
  final bool hasText;
  final bool hasTransparency;

  double get aspectRatio => width / height;
}

/// 打开后即可拿到的文档级信息。
class DocumentInfo {
  const DocumentInfo({
    required this.path,
    required this.pageCount,
    this.title,
    this.author,
    this.security = const DocumentSecurity(),
    this.repairCount,
  });

  final String path;
  final int pageCount;
  final String? title;
  final String? author;

  /// Independent encryption state, unlock state, print permission and session
  /// identity.  With an older native library the encryption fact and print
  /// permission stay unknown while the lock state is still reported.
  final DocumentSecurity security;

  /// True when the file has an /Encrypt dictionary, false when it does not,
  /// and null when the loaded native library cannot report the fact.
  bool? get encrypted => switch (security.encryption) {
    DocumentEncryption.encrypted => true,
    DocumentEncryption.none => false,
    DocumentEncryption.unknown => null,
  };

  /// 打开时实际执行的修复动作数。引擎未提供此信息时为 null。
  final int? repairCount;
}

/// 位图请求：只出 RGBA8（小端），区域与缩放都由调用方决定。
class RasterRequest {
  const RasterRequest({
    required this.page,
    required this.scale,
    required this.outWidth,
    required this.outHeight,
    this.x = 0,
    this.y = 0,
    this.width = 0,
    this.height = 0,
  });

  final int page;

  /// 1.0 = 72 dpi。
  final double scale;

  /// 页面坐标下的取景区域；宽高为 0 表示整页。
  final double x;
  final double y;
  final double width;
  final double height;

  final int outWidth;
  final int outHeight;

  bool get isFullPage => width <= 0 || height <= 0;

  int get byteLength => outWidth * outHeight * 4;
}

/// 一页位图。`rgba` 长度恒为 `width * height * 4`，行间无 padding。
class Raster {
  Raster({
    required this.width,
    required this.height,
    required this.rgba,
    this.opsSkipped = 0,
  }) : assert(rgba.length == width * height * 4, 'RGBA 长度必须等于 w*h*4');

  final int width;
  final int height;
  final Uint8List rgba;

  /// 渲染器报告跳过的显示列表操作数。
  ///
  /// 包括未知操作类型与图像解码失败等。0 只表示本次诊断没有报告跳过，
  /// **不能**据此证明页面全部内容均受支持；需要完整性结论时读取
  /// `diagnostics`。
  final int opsSkipped;

  int get byteLength => rgba.length;
}

/// 文档源：一个句柄 = 一个文档，**不是线程安全的**。
///
/// 实现方负责：句柄释放（幂等）、取消（可从其他 isolate 触发）、
/// 以及内存预算（超限抛 [EngineErrorCode.limit]，绝不 OOM）。
abstract class DocumentSource {
  Future<DocumentInfo> open(String path, {String? password});

  Future<PageInfo> pageInfo(int page);

  Future<Raster> rasterize(RasterRequest request);

  /// 书签目录（深度优先，压平）。空文档或没有目录时返回空列表。
  Future<List<OutlineEntry>> outline();

  /// 一页的文本快照；用于搜索与文本选择。
  Future<PageText> pageText(int page);

  /// 幂等；未打开时调用应直接返回。
  Future<void> close();

  bool get isOpen;
}
