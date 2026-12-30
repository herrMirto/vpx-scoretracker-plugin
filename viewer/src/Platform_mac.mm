// license:GPLv3+
#include "Platform.h"
#include "GameRecord.h"
#import <AppKit/AppKit.h>

namespace ScoreTracker::Viewer::Platform {
std::optional<std::string> ChooseFolder(void* window, const std::string& title, const std::string& start) {
   @autoreleasepool {
      NSOpenPanel* panel = [NSOpenPanel openPanel];
      panel.canChooseDirectories = YES;
      panel.canChooseFiles = NO;
      panel.allowsMultipleSelection = NO;
      panel.canCreateDirectories = NO;
      panel.message = [NSString stringWithUTF8String:title.c_str()];
      if (!start.empty()) panel.directoryURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:start.c_str()] isDirectory:YES];
      (void)window;
      [NSApp activateIgnoringOtherApps:YES];
      if ([panel runModal] != NSModalResponseOK || panel.URLs.count == 0) return std::nullopt;
      return std::string(panel.URLs.firstObject.path.UTF8String);
   }
}

void Reveal(const fs::path& path) {
   @autoreleasepool {
      NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:PathUtf8(path).c_str()]];
      [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[url]];
   }
}

void OpenUrl(const std::string& url) {
   @autoreleasepool { [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@(url.c_str())]]; }
}

void Maximize(void* window) {
   NSWindow* native = (__bridge NSWindow*)window;
   NSScreen* screen = native.screen ?: [NSScreen mainScreen];
   if (screen) [native setFrame:screen.visibleFrame display:YES];
}

void BringToFront(void* window) {
   NSWindow* native = (__bridge NSWindow*)window;
   if (native.miniaturized) [native deminiaturize:nil];
   [native makeKeyAndOrderFront:nil];
   [NSApp activateIgnoringOtherApps:YES];
}
}
