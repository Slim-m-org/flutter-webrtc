import 'dart:async';
import 'dart:typed_data';

/// An application is every window of one program, on the platforms that can share one.
enum SourceType { Screen, Window, Application }

final desktopSourceTypeToString = <SourceType, String>{
  SourceType.Screen: 'screen',
  SourceType.Window: 'window',
  SourceType.Application: 'application',
};

final tringToDesktopSourceType = <String, SourceType>{
  'screen': SourceType.Screen,
  'window': SourceType.Window,
  'application': SourceType.Application,
};

class ThumbnailSize {
  ThumbnailSize(this.width, this.height);
  factory ThumbnailSize.fromMap(Map<dynamic, dynamic> map) {
    return ThumbnailSize(map['width'], map['height']);
  }
  int width;
  int height;

  Map<String, int> toMap() => {'width': width, 'height': height};
}

abstract class DesktopCapturerSource {
  /// The identifier of a window or screen that can be used as a
  /// chromeMediaSourceId constraint when calling
  String get id;

  /// A screen source will be named either Entire Screen or Screen index,
  /// while the name of a window source will match the window title.
  String get name;

  ///A thumbnail image of the source. jpeg encoded.
  Uint8List? get thumbnail;

  /// specified in the options passed to desktopCapturer.getSources.
  /// The actual size depends on the scale of the screen or window.
  ThumbnailSize get thumbnailSize;

  /// The type of the source.
  SourceType get type;

  StreamController<String> get onNameChanged => throw UnimplementedError();

  StreamController<Uint8List> get onThumbnailChanged =>
      throw UnimplementedError();
}

abstract class DesktopCapturer {
  StreamController<DesktopCapturerSource> get onAdded =>
      throw UnimplementedError();
  StreamController<DesktopCapturerSource> get onRemoved =>
      throw UnimplementedError();
  StreamController<DesktopCapturerSource> get onNameChanged =>
      throw UnimplementedError();
  StreamController<DesktopCapturerSource> get onThumbnailChanged =>
      throw UnimplementedError();

  /// The source id of a running capture the platform gave up on, such as a
  /// shared window that was closed.
  StreamController<String> get onCaptureError => throw UnimplementedError();

  /// The source id of a share whose system audio stopped while the share
  /// itself goes on, such as after the audio service restarted.
  StreamController<String> get onLoopbackError => throw UnimplementedError();

  /// The source id of a shared screen that has no picture for now, such as a
  /// monitor that was unplugged. Can be short, also right after a share
  /// begins. Windows and Linux only.
  StreamController<String> get onCapturePaused => throw UnimplementedError();

  /// The source id of a paused screen whose picture is back. A share that
  /// stops while paused does not send this.
  StreamController<String> get onCaptureResumed => throw UnimplementedError();

  ///Get the screen source of the specified types
  Future<List<DesktopCapturerSource>> getSources({
    required List<SourceType> types,
    ThumbnailSize? thumbnailSize,
  });

  /// Updates the list of screen sources of the specified types
  Future<bool> updateSources({required List<SourceType> types});
}
