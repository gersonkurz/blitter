#import "BlitterEditorBridge.h"
#import "ScintillaView.h"
#import "Scintilla.h"
#import "ILexer.h"
#import "ILoader.h"
#import "Lexilla.h"
#import "SciLexer.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <regex>
#include <set>
#include <string>
#include <vector>

@implementation BlitterEditorLoadResult
@end

@implementation BlitterEditorFilterResult
@end

namespace {

constexpr int kMarkIndicator = 8;
constexpr int kBookmarkMarker = 1;
constexpr unsigned int kBookmarkMask = 1u << kBookmarkMarker;

inline bool IsBraceChar(char ch) noexcept {
    return ch == '[' || ch == ']' || ch == '(' || ch == ')' || ch == '{' || ch == '}';
}

inline int RgbToSci(uint32_t rgb) {
    const int r = static_cast<int>((rgb >> 16) & 0xFF);
    const int g = static_cast<int>((rgb >> 8) & 0xFF);
    const int b = static_cast<int>(rgb & 0xFF);
    return (b << 16) | (g << 8) | r;
}

inline int RgbaToSci(uint32_t rgb, uint8_t alpha) {
    return RgbToSci(rgb) | (static_cast<int>(alpha) << 24);
}

std::string UnescapeBackslashes(const std::string &input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '\\' && i + 1 < input.size()) {
            const char next = input[++i];
            switch (next) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '\\': out.push_back('\\'); break;
                default:
                    out.push_back('\\');
                    out.push_back(next);
                    break;
            }
        } else {
            out.push_back(input[i]);
        }
    }
    return out;
}

int DetectEolFromChunk(const char *data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '\r') {
            if (i + 1 < len && data[i + 1] == '\n') {
                return SC_EOL_CRLF;
            }
            return SC_EOL_CR;
        }
        if (data[i] == '\n') {
            return SC_EOL_LF;
        }
    }
    return SC_EOL_LF;
}

bool IsValidUtf8(const uint8_t *data, size_t len) noexcept {
    size_t i = 0;
    while (i < len) {
        const uint8_t c = data[i];
        if (c < 0x80) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= len) return true; // truncated at chunk boundary
            if ((data[i + 1] & 0xC0) != 0x80 || c < 0xC2) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= len) return true;
            if ((data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80) return false;
            if (c == 0xE0 && data[i + 1] < 0xA0) return false;
            if (c == 0xED && data[i + 1] >= 0xA0) return false; // UTF-16 surrogates invalid in UTF-8
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= len) return true;
            if ((data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80 || (data[i + 3] & 0xC0) != 0x80) {
                return false;
            }
            if (c == 0xF0 && data[i + 1] < 0x90) return false;
            if (c > 0xF4 || (c == 0xF4 && data[i + 1] >= 0x90)) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

size_t TrimIncompleteUtf8Tail(const uint8_t *data, size_t len) noexcept {
    if (len == 0) return 0;
    size_t i = len;
    size_t back = 0;
    while (i > 0 && back < 4) {
        --i;
        ++back;
        const uint8_t b = data[i];
        if ((b & 0xC0) != 0x80) {
            size_t expected = 1;
            if ((b & 0xE0) == 0xC0) expected = 2;
            else if ((b & 0xF0) == 0xE0) expected = 3;
            else if ((b & 0xF8) == 0xF0) expected = 4;
            return (i + expected > len) ? i : len;
        }
    }
    return len;
}

void AppendCodePointUtf8(uint32_t cp, std::string &out) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        AppendCodePointUtf8(0xFFFD, out);
    }
}

std::string Latin1ToUtf8(const uint8_t *data, size_t len) {
    std::string out;
    out.reserve(len + len / 8);
    for (size_t i = 0; i < len; ++i) {
        AppendCodePointUtf8(data[i], out);
    }
    return out;
}

std::string Utf16ChunkToUtf8(const uint8_t *data, size_t byteLen, bool bigEndian, uint16_t &pendingHighSurrogate) {
    std::string out;
    out.reserve(byteLen);
    const size_t units = byteLen / 2;
    for (size_t i = 0; i < units; ++i) {
        const uint16_t unit = bigEndian
            ? static_cast<uint16_t>((static_cast<uint16_t>(data[i * 2]) << 8) | data[i * 2 + 1])
            : static_cast<uint16_t>(data[i * 2] | (static_cast<uint16_t>(data[i * 2 + 1]) << 8));
        if (pendingHighSurrogate != 0) {
            if (unit >= 0xDC00 && unit <= 0xDFFF) {
                const uint32_t cp = 0x10000 + ((static_cast<uint32_t>(pendingHighSurrogate - 0xD800) << 10) |
                                               static_cast<uint32_t>(unit - 0xDC00));
                AppendCodePointUtf8(cp, out);
                pendingHighSurrogate = 0;
                continue;
            }
            AppendCodePointUtf8(0xFFFD, out);
            pendingHighSurrogate = 0;
        }
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            pendingHighSurrogate = unit;
        } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
            AppendCodePointUtf8(0xFFFD, out);
        } else {
            AppendCodePointUtf8(unit, out);
        }
    }
    return out;
}

NSData *EncodeUtf8ForSaving(const char *rawPtr, size_t length, BlitterEditorEncoding encoding) {
    const uint8_t *bytes = reinterpret_cast<const uint8_t *>(rawPtr);
    switch (encoding) {
        case BlitterEditorEncodingUTF8: {
            if (length == 0 || !rawPtr) return [NSData data];
            return [NSData dataWithBytes:rawPtr length:length];
        }
        case BlitterEditorEncodingUTF8BOM: {
            static const uint8_t bom[3] = {0xEF, 0xBB, 0xBF};
            NSMutableData *out = [NSMutableData dataWithCapacity:length + 3];
            [out appendBytes:bom length:3];
            if (length > 0 && rawPtr) [out appendBytes:rawPtr length:length];
            return out;
        }
        case BlitterEditorEncodingUTF16LE:
        case BlitterEditorEncodingUTF16BE: {
            const BOOL bigEndian = (encoding == BlitterEditorEncodingUTF16BE);
            const uint8_t bom[2] = {bigEndian ? static_cast<uint8_t>(0xFE) : static_cast<uint8_t>(0xFF),
                                    bigEndian ? static_cast<uint8_t>(0xFF) : static_cast<uint8_t>(0xFE)};
            NSMutableData *out = [NSMutableData dataWithCapacity:length * 2 + 2];
            [out appendBytes:bom length:2];
            if (length > 0 && rawPtr) {
                NSString *str = [[NSString alloc] initWithBytes:rawPtr length:length encoding:NSUTF8StringEncoding];
                if (!str) {
                    str = [[NSString alloc] initWithBytes:rawPtr length:length encoding:NSISOLatin1StringEncoding];
                }
                if (str) {
                    NSData *encoded = [str dataUsingEncoding:(bigEndian ? NSUTF16BigEndianStringEncoding
                                                                        : NSUTF16LittleEndianStringEncoding)];
                    if (encoded) [out appendData:encoded];
                }
            }
            return out;
        }
        case BlitterEditorEncodingLatin1: {
            NSMutableData *out = [NSMutableData dataWithCapacity:length];
            size_t i = 0;
            while (i < length && bytes != nullptr) {
                const uint8_t c = bytes[i];
                uint32_t cp = '?';
                if (c < 0x80) {
                    cp = c;
                    i += 1;
                } else if ((c & 0xE0) == 0xC0 && i + 1 < length && (bytes[i + 1] & 0xC0) == 0x80) {
                    cp = ((c & 0x1F) << 6) | (bytes[i + 1] & 0x3F);
                    i += 2;
                } else if ((c & 0xF0) == 0xE0 && i + 2 < length &&
                           (bytes[i + 1] & 0xC0) == 0x80 && (bytes[i + 2] & 0xC0) == 0x80) {
                    cp = ((c & 0x0F) << 12) | ((bytes[i + 1] & 0x3F) << 6) | (bytes[i + 2] & 0x3F);
                    i += 3;
                } else if ((c & 0xF8) == 0xF0 && i + 3 < length &&
                           (bytes[i + 1] & 0xC0) == 0x80 && (bytes[i + 2] & 0xC0) == 0x80 &&
                           (bytes[i + 3] & 0xC0) == 0x80) {
                    cp = ((c & 0x07) << 18) | ((bytes[i + 1] & 0x3F) << 12) |
                         ((bytes[i + 2] & 0x3F) << 6) | (bytes[i + 3] & 0x3F);
                    i += 4;
                } else {
                    i += 1;
                }
                const uint8_t outByte = (cp <= 0xFF) ? static_cast<uint8_t>(cp) : static_cast<uint8_t>('?');
                [out appendBytes:&outByte length:1];
            }
            return out;
        }
    }
    return [NSData data];
}

int BuildSearchFlags(BOOL matchCase, BOOL wholeWord, BOOL regex) {
    int flags = 0;
    if (matchCase) flags |= SCFIND_MATCHCASE;
    if (wholeWord) flags |= SCFIND_WHOLEWORD;
    if (regex) flags |= SCFIND_REGEXP | SCFIND_CXX11REGEX;
    return flags;
}

} // namespace

@interface BlitterSCIContentView : SCIContentView
@property (nonatomic, copy, nullable) void (^onFilesDropped)(NSArray<NSString *> *paths);
@property (nonatomic, copy, nullable) NSMenu * _Nullable (^contextMenuProvider)(void);
@end

@implementation BlitterSCIContentView

- (NSArray<NSString *> *)droppedFilePathsFrom:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
    NSArray<NSURL *> *urls = [pb readObjectsForClasses:@[[NSURL class]]
                                               options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    if (urls.count == 0) {
        return nil;
    }
    NSMutableArray<NSString *> *paths = [NSMutableArray arrayWithCapacity:urls.count];
    for (NSURL *url in urls) {
        if (url.isFileURL && url.path.length > 0) {
            [paths addObject:url.path];
        }
    }
    return paths.count > 0 ? paths : nil;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    if ([self droppedFilePathsFrom:sender].count > 0) {
        return NSDragOperationCopy;
    }
    return [super draggingEntered:sender];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    if ([self droppedFilePathsFrom:sender].count > 0) {
        return NSDragOperationCopy;
    }
    return [super draggingUpdated:sender];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSArray<NSString *> *paths = [self droppedFilePathsFrom:sender];
    if (paths.count > 0 && self.onFilesDropped) {
        self.onFilesDropped(paths);
        return YES;
    }
    return [super performDragOperation:sender];
}

- (NSMenu *)menuForEvent:(NSEvent *)event {
    if (self.contextMenuProvider) {
        NSMenu *customMenu = self.contextMenuProvider();
        if (customMenu) {
            return customMenu;
        }
    }
    return [super menuForEvent:event];
}

@end

@interface BlitterScintillaView : ScintillaView
@end

@implementation BlitterScintillaView

+ (Class)contentViewClass {
    return [BlitterSCIContentView class];
}

@end

@interface BlitterScintillaHost () <ScintillaNotificationProtocol>
@property (nonatomic, strong) BlitterScintillaView *sciView;
@property (nonatomic, assign) BOOL isLargeFileMode;
@property (nonatomic, assign) BOOL autoIndentEnabled;
@property (nonatomic, assign) BOOL lineNumbersVisible;
@property (nonatomic, assign) BOOL foldMarginVisible;
@property (nonatomic, assign) sptr_t selectionSearchStart;
@property (nonatomic, assign) sptr_t selectionSearchEnd;
@property (nonatomic, assign) sptr_t lastSelectionMatchStart;
@property (nonatomic, assign) sptr_t lastSelectionMatchEnd;
@end

@implementation BlitterScintillaHost

- (instancetype)initWithFrame:(NSRect)frameRect {
    self = [super initWithFrame:frameRect];
    if (self) {
        _sciView = [[BlitterScintillaView alloc] initWithFrame:self.bounds];
        _sciView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        _sciView.delegate = self;
        [self addSubview:_sciView];
        [self configureDefaults];
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
        if ([_sciView.content isKindOfClass:[BlitterSCIContentView class]]) {
            BlitterSCIContentView *content = (BlitterSCIContentView *)_sciView.content;
            [content registerForDraggedTypes:@[NSPasteboardTypeFileURL, NSPasteboardTypeString]];
            __weak BlitterScintillaHost *weakSelf = self;
            content.onFilesDropped = ^(NSArray<NSString *> *paths) {
                if (weakSelf.onFilesDropped) {
                    weakSelf.onFilesDropped(paths);
                }
            };
            content.contextMenuProvider = ^NSMenu * _Nullable {
                return weakSelf.contextMenuProvider ? weakSelf.contextMenuProvider() : nil;
            };
        }
    }
    return self;
}

- (void)dealloc {
    _sciView.delegate = nil;
    if ([_sciView.content isKindOfClass:[BlitterSCIContentView class]]) {
        BlitterSCIContentView *content = (BlitterSCIContentView *)_sciView.content;
        content.onFilesDropped = nil;
        content.contextMenuProvider = nil;
    }
}

- (void)configureDefaults {
    _autoIndentEnabled = YES;
    _lineNumbersVisible = YES;
    _foldMarginVisible = YES;
    [_sciView message:SCI_SETCODEPAGE wParam:SC_CP_UTF8 lParam:0];
    [_sciView message:SCI_SETEDGECOLUMN wParam:120 lParam:0];
    [_sciView message:SCI_SETEDGEMODE wParam:EDGE_NONE lParam:0];
    [_sciView message:SCI_SETTABWIDTH wParam:4 lParam:0];
    [_sciView message:SCI_SETINDENT wParam:4 lParam:0];
    [_sciView message:SCI_SETUSETABS wParam:0 lParam:0];
    [_sciView message:SCI_SETINDENTATIONGUIDES wParam:SC_IV_LOOKBOTH lParam:0];
    [_sciView message:SCI_SETMARGINTYPEN wParam:0 lParam:SC_MARGIN_NUMBER];
    [_sciView message:SCI_SETMARGINWIDTHN wParam:0 lParam:48];
    [_sciView message:SCI_SETMARGINTYPEN wParam:1 lParam:SC_MARGIN_SYMBOL];
    [_sciView message:SCI_SETMARGINMASKN wParam:1 lParam:kBookmarkMask];
    [_sciView message:SCI_SETMARGINWIDTHN wParam:1 lParam:14];
    [_sciView message:SCI_SETMARGINSENSITIVEN wParam:1 lParam:1];
    [_sciView message:SCI_MARKERDEFINE wParam:kBookmarkMarker lParam:SC_MARK_BOOKMARK];
    [_sciView message:SCI_SETMARGINWIDTHN wParam:2 lParam:14];
    [_sciView message:SCI_SETMARGINTYPEN wParam:2 lParam:SC_MARGIN_SYMBOL];
    [_sciView message:SCI_SETMARGINMASKN wParam:2 lParam:SC_MASK_FOLDERS];
    [_sciView message:SCI_SETMARGINSENSITIVEN wParam:2 lParam:1];
    [_sciView message:SCI_MARKERDEFINE wParam:SC_MARKNUM_FOLDEROPEN lParam:SC_MARK_BOXMINUS];
    [_sciView message:SCI_MARKERDEFINE wParam:SC_MARKNUM_FOLDER lParam:SC_MARK_BOXPLUS];
    [_sciView message:SCI_MARKERDEFINE wParam:SC_MARKNUM_FOLDERSUB lParam:SC_MARK_VLINE];
    [_sciView message:SCI_MARKERDEFINE wParam:SC_MARKNUM_FOLDERTAIL lParam:SC_MARK_LCORNER];
    [_sciView message:SCI_MARKERDEFINE wParam:SC_MARKNUM_FOLDEREND lParam:SC_MARK_BOXPLUSCONNECTED];
    [_sciView message:SCI_MARKERDEFINE wParam:SC_MARKNUM_FOLDEROPENMID lParam:SC_MARK_BOXMINUSCONNECTED];
    [_sciView message:SCI_MARKERDEFINE wParam:SC_MARKNUM_FOLDERMIDTAIL lParam:SC_MARK_TCORNER];
    [_sciView message:SCI_SETFOLDFLAGS wParam:SC_FOLDFLAG_LINEAFTER_CONTRACTED lParam:0];
    [_sciView message:SCI_SETAUTOMATICFOLD wParam:(SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE) lParam:0];
    [_sciView message:SCI_SETMULTIPLESELECTION wParam:1 lParam:0];
    [_sciView message:SCI_SETADDITIONALSELECTIONTYPING wParam:1 lParam:0];
    [_sciView message:SCI_SETMULTIPASTE wParam:SC_MULTIPASTE_EACH lParam:0];
    [_sciView message:SCI_SETADDITIONALCARETSBLINK wParam:1 lParam:0];
    [_sciView message:SCI_SETBUFFEREDDRAW wParam:0 lParam:0];
    [_sciView message:SCI_SETTECHNOLOGY wParam:SC_TECHNOLOGY_DEFAULT lParam:0];
    [_sciView message:SCI_SETMODEVENTMASK wParam:(SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT | SC_PERFORMED_USER | SC_PERFORMED_UNDO | SC_PERFORMED_REDO) lParam:0];
    [_sciView message:SCI_INDICSETSTYLE wParam:kMarkIndicator lParam:INDIC_ROUNDBOX];
    [_sciView message:SCI_INDICSETALPHA wParam:kMarkIndicator lParam:70];
    [_sciView message:SCI_INDICSETOUTLINEALPHA wParam:kMarkIndicator lParam:180];
}

#pragma mark - Drag & Drop

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
    if ([pb canReadObjectForClasses:@[[NSURL class]] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}]) {
        return NSDragOperationCopy;
    }
    return NSDragOperationNone;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
    NSArray<NSURL *> *urls = [pb readObjectsForClasses:@[[NSURL class]]
                                               options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    if (urls.count == 0) {
        return NO;
    }
    NSMutableArray<NSString *> *paths = [NSMutableArray arrayWithCapacity:urls.count];
    for (NSURL *url in urls) {
        if (url.isFileURL && url.path.length > 0) {
            [paths addObject:url.path];
        }
    }
    if (paths.count > 0 && self.onFilesDropped) {
        self.onFilesDropped(paths);
        return YES;
    }
    return NO;
}

#pragma mark - ScintillaNotificationProtocol

- (void)notification:(SCNotification *)notification {
    if (!notification) {
        return;
    }
    switch (notification->nmhdr.code) {
        case SCN_SAVEPOINTREACHED:
            if (self.onModified) {
                self.onModified(NO);
            }
            break;
        case SCN_SAVEPOINTLEFT:
            if (self.onModified) {
                self.onModified(YES);
            }
            break;
        case SCN_MODIFIED:
            if ((notification->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) != 0) {
                [self updateLineNumberMarginWidth];
            }
            break;
        case SCN_UPDATEUI:
            [self updateBraceHighlight];
            if (self.onUpdateUI) {
                self.onUpdateUI(self.currentLine, self.currentColumn, self.lineCount, self.selectionLength);
            }
            break;
        case SCN_MARGINCLICK:
            if (notification->margin == 1) {
                const sptr_t line = [_sciView message:SCI_LINEFROMPOSITION
                                               wParam:static_cast<uptr_t>(notification->position)
                                               lParam:0];
                [self toggleBookmarkAtZeroBasedLine:line];
            }
            break;
        case SCN_CHARADDED:
            if (_autoIndentEnabled && !self.isLargeFileMode) {
                [self maintainIndentationForChar:notification->ch];
            }
            break;
        case SCN_FOCUSIN:
            if (self.onFocus) {
                self.onFocus();
            }
            break;
        default:
            break;
    }
}

- (void)updateLineNumberMarginWidth {
    if (!_lineNumbersVisible) {
        [_sciView message:SCI_SETMARGINWIDTHN wParam:0 lParam:0];
        return;
    }
    const NSInteger lines = MAX(1, self.lineCount);
    NSInteger digits = 1;
    NSInteger n = lines;
    while (n >= 10) {
        n /= 10;
        digits += 1;
    }
    digits = MAX(digits, 3);
    std::string sample(static_cast<size_t>(digits) + 2, '9');
    const sptr_t width = [_sciView message:SCI_TEXTWIDTH
                                    wParam:STYLE_LINENUMBER
                                    lParam:reinterpret_cast<sptr_t>(sample.c_str())];
    [_sciView message:SCI_SETMARGINWIDTHN wParam:0 lParam:MAX(36, width + 10)];
}

#pragma mark - Lexer Registry

+ (NSString *)detectLexerForPath:(NSString *)filePath {
    if (filePath.length == 0) {
        return @"null";
    }
    NSString *filename = filePath.lastPathComponent.lowercaseString;
    NSString *ext = filePath.pathExtension.lowercaseString;

    if ([filename isEqualToString:@"cmakelists.txt"]) return @"cmake";
    if ([filename isEqualToString:@"justfile"] || [filename isEqualToString:@"makefile"]) return @"makefile";

    NSSet<NSString *> *cppExts = [NSSet setWithArray:@[
        @"c", @"cc", @"cpp", @"cxx", @"h", @"hh", @"hpp", @"hxx", @"inl", @"idl",
        @"m", @"mm", @"swift", @"cs", @"java", @"js", @"ts", @"tsx", @"jsx"
    ]];
    if ([cppExts containsObject:ext]) return @"cpp";
    if ([ext isEqualToString:@"rs"]) return @"rust";
    if ([ext isEqualToString:@"py"] || [ext isEqualToString:@"pyw"]) return @"python";
    if ([ext isEqualToString:@"json"] || [ext isEqualToString:@"jsonc"]) return @"json";
    if ([ext isEqualToString:@"yml"] || [ext isEqualToString:@"yaml"]) return @"yaml";
    if ([ext isEqualToString:@"md"] || [ext isEqualToString:@"markdown"]) return @"markdown";
    NSSet<NSString *> *xmlExts = [NSSet setWithArray:@[
        @"xml", @"xaml", @"vcxproj", @"props", @"targets", @"slnx", @"manifest", @"svg", @"plist", @"xib", @"storyboard"
    ]];
    if ([xmlExts containsObject:ext]) return @"xml";
    if ([ext isEqualToString:@"html"] || [ext isEqualToString:@"htm"]) return @"hypertext";
    if ([ext isEqualToString:@"css"]) return @"css";
    if ([ext isEqualToString:@"toml"]) return @"toml";
    if ([ext isEqualToString:@"ps1"] || [ext isEqualToString:@"psm1"] || [ext isEqualToString:@"psd1"]) return @"powershell";
    if ([ext isEqualToString:@"bat"] || [ext isEqualToString:@"cmd"]) return @"batch";
    if ([ext isEqualToString:@"sh"] || [ext isEqualToString:@"bash"] || [ext isEqualToString:@"zsh"]) return @"bash";
    if ([ext isEqualToString:@"sql"]) return @"sql";
    if ([ext isEqualToString:@"ini"] || [ext isEqualToString:@"cfg"] || [ext isEqualToString:@"properties"]) return @"props";
    if ([ext isEqualToString:@"diff"] || [ext isEqualToString:@"patch"]) return @"diff";
    if ([ext isEqualToString:@"lua"]) return @"lua";
    if ([ext isEqualToString:@"cmake"]) return @"cmake";
    return @"null";
}

+ (NSString *)displayNameForLexer:(NSString *)lexerName {
    static NSDictionary<NSString *, NSString *> *names = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        names = @{
            @"null": @"Plain Text",
            @"cpp": @"C / C++ / Swift",
            @"rust": @"Rust",
            @"python": @"Python",
            @"json": @"JSON",
            @"yaml": @"YAML",
            @"markdown": @"Markdown",
            @"xml": @"XML",
            @"hypertext": @"HTML",
            @"css": @"CSS",
            @"toml": @"TOML",
            @"powershell": @"PowerShell",
            @"batch": @"Batch",
            @"bash": @"Shell",
            @"sql": @"SQL",
            @"props": @"Properties",
            @"diff": @"Diff",
            @"lua": @"Lua",
            @"cmake": @"CMake",
            @"makefile": @"Makefile",
        };
    });
    return names[lexerName] ?: @"Plain Text";
}

+ (NSArray<NSString *> *)supportedLexers {
    return @[
        @"null", @"cpp", @"rust", @"python", @"json", @"yaml", @"toml", @"markdown",
        @"xml", @"hypertext", @"css", @"bash", @"powershell", @"batch", @"sql",
        @"lua", @"diff", @"cmake", @"makefile", @"props"
    ];
}

#pragma mark - Document Lifecycle & Async ILoader

- (nullable void *)createDocumentLarge:(BOOL)isLarge {
    const int options = isLarge ? SC_DOCUMENTOPTION_TEXT_LARGE : SC_DOCUMENTOPTION_DEFAULT;
    return reinterpret_cast<void *>([_sciView message:SCI_CREATEDOCUMENT wParam:0 lParam:options]);
}

- (void)setDocumentPointer:(void *)docPtr {
    _selectionSearchStart = 0;
    _selectionSearchEnd = 0;
    _lastSelectionMatchStart = 0;
    _lastSelectionMatchEnd = 0;
    [_sciView message:SCI_SETDOCPOINTER wParam:0 lParam:reinterpret_cast<sptr_t>(docPtr)];
    [_sciView message:SCI_SETCODEPAGE wParam:SC_CP_UTF8 lParam:0];
    [self updateLineNumberMarginWidth];
}

- (void)releaseDocumentPointer:(void *)docPtr {
    if (docPtr != nullptr) {
        [_sciView message:SCI_RELEASEDOCUMENT wParam:0 lParam:reinterpret_cast<sptr_t>(docPtr)];
    }
}

- (void)loadFileAtPath:(NSString *)path
   largeThresholdBytes:(uint64_t)thresholdBytes
            completion:(void (^)(BlitterEditorLoadResult *result))completion {
    NSError *attrError = nil;
    NSDictionary<NSFileAttributeKey, id> *attrs = [[NSFileManager defaultManager] attributesOfItemAtPath:path error:&attrError];
    if (!attrs) {
        BlitterEditorLoadResult *res = [BlitterEditorLoadResult new];
        res.errorMessage = attrError.localizedDescription ?: @"Could not inspect file.";
        completion(res);
        return;
    }
    const uint64_t fileSize = [attrs fileSize];
    NSDate *modDate = attrs[NSFileModificationDate];
    const BOOL isLarge = fileSize >= thresholdBytes;
    const int options = isLarge ? SC_DOCUMENTOPTION_TEXT_LARGE : SC_DOCUMENTOPTION_DEFAULT;
    const uptr_t allocBytes = static_cast<uptr_t>(std::min<uint64_t>(fileSize, static_cast<uint64_t>(SIZE_MAX / 2)));
    Scintilla::ILoader *loader = reinterpret_cast<Scintilla::ILoader *>(
        [_sciView message:SCI_CREATELOADER wParam:allocBytes lParam:options]
    );
    if (!loader) {
        BlitterEditorLoadResult *res = [BlitterEditorLoadResult new];
        res.errorMessage = @"Could not create Scintilla ILoader.";
        completion(res);
        return;
    }

    NSString *pathCopy = [path copy];
    __weak BlitterScintillaHost *weakSelf = self;
    BlitterScintillaView *sciView = _sciView;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        std::ifstream in(pathCopy.fileSystemRepresentation, std::ios::binary);
        if (!in.is_open()) {
            loader->Release();
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!weakSelf) {
                    return;
                }
                BlitterEditorLoadResult *res = [BlitterEditorLoadResult new];
                res.errorMessage = @"Could not open file for reading.";
                completion(res);
            });
            return;
        }

        std::vector<char> buffer(256 * 1024);
        std::vector<uint8_t> carry;
        bool firstChunk = true;
        bool detectedEolDone = false;
        int detectedEol = SC_EOL_LF;
        BlitterEditorEncoding detectedEncoding = BlitterEditorEncodingUTF8;
        uint16_t pendingHighSurrogate = 0;
        uint64_t totalRead = 0;
        bool failed = false;
        NSString *failureMessage = nil;

        auto feedUtf8 = [&](const char *utf8Ptr, size_t utf8Len) -> bool {
            if (utf8Len == 0) return true;
            if (!detectedEolDone) {
                detectedEol = DetectEolFromChunk(utf8Ptr, utf8Len);
                detectedEolDone = true;
            }
            const int status = loader->AddData(utf8Ptr, static_cast<Sci_Position>(utf8Len));
            if (status != SC_STATUS_OK) {
                failed = true;
                failureMessage = @"Out of memory while loading file into editor.";
                return false;
            }
            return true;
        };

        while (in.good()) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            std::streamsize count = in.gcount();
            if (count <= 0) {
                break;
            }
            totalRead += static_cast<uint64_t>(count);

            std::vector<uint8_t> chunk;
            const uint8_t *rawPtr = nullptr;
            size_t rawLen = 0;
            if (!carry.empty()) {
                chunk.reserve(carry.size() + static_cast<size_t>(count));
                chunk.insert(chunk.end(), carry.begin(), carry.end());
                chunk.insert(chunk.end(),
                             reinterpret_cast<const uint8_t *>(buffer.data()),
                             reinterpret_cast<const uint8_t *>(buffer.data()) + count);
                carry.clear();
                rawPtr = chunk.data();
                rawLen = chunk.size();
            } else {
                rawPtr = reinterpret_cast<const uint8_t *>(buffer.data());
                rawLen = static_cast<size_t>(count);
            }

            if (firstChunk) {
                firstChunk = false;
                if (rawLen >= 3 && rawPtr[0] == 0xEF && rawPtr[1] == 0xBB && rawPtr[2] == 0xBF) {
                    detectedEncoding = BlitterEditorEncodingUTF8BOM;
                    rawPtr += 3;
                    rawLen -= 3;
                } else if (rawLen >= 2 && rawPtr[0] == 0xFF && rawPtr[1] == 0xFE) {
                    detectedEncoding = BlitterEditorEncodingUTF16LE;
                    rawPtr += 2;
                    rawLen -= 2;
                } else if (rawLen >= 2 && rawPtr[0] == 0xFE && rawPtr[1] == 0xFF) {
                    detectedEncoding = BlitterEditorEncodingUTF16BE;
                    rawPtr += 2;
                    rawLen -= 2;
                } else if (IsValidUtf8(rawPtr, rawLen)) {
                    detectedEncoding = BlitterEditorEncodingUTF8;
                } else {
                    detectedEncoding = BlitterEditorEncodingLatin1;
                }
            }

            if (rawLen == 0) {
                continue;
            }

            if (detectedEncoding == BlitterEditorEncodingUTF16LE ||
                detectedEncoding == BlitterEditorEncodingUTF16BE) {
                const size_t evenLen = rawLen & ~static_cast<size_t>(1);
                if (evenLen < rawLen) {
                    carry.push_back(rawPtr[evenLen]);
                }
                if (evenLen > 0) {
                    const std::string utf8 = Utf16ChunkToUtf8(
                        rawPtr, evenLen, detectedEncoding == BlitterEditorEncodingUTF16BE, pendingHighSurrogate);
                    if (!feedUtf8(utf8.data(), utf8.size())) break;
                }
            } else if (detectedEncoding == BlitterEditorEncodingLatin1) {
                const std::string utf8 = Latin1ToUtf8(rawPtr, rawLen);
                if (!feedUtf8(utf8.data(), utf8.size())) break;
            } else {
                const size_t completeLen = TrimIncompleteUtf8Tail(rawPtr, rawLen);
                if (completeLen < rawLen) {
                    carry.assign(rawPtr + completeLen, rawPtr + rawLen);
                }
                if (completeLen > 0) {
                    if (IsValidUtf8(rawPtr, completeLen)) {
                        if (!feedUtf8(reinterpret_cast<const char *>(rawPtr), completeLen)) break;
                    } else {
                        const std::string utf8 = Latin1ToUtf8(rawPtr, completeLen);
                        if (!feedUtf8(utf8.data(), utf8.size())) break;
                    }
                }
            }
        }

        if (!failed && in.bad()) {
            failed = true;
            failureMessage = @"I/O error while reading file from disk.";
        }

        // Flush any trailing carry bytes / lone high surrogate at EOF.
        if (!failed) {
            if (pendingHighSurrogate != 0) {
                std::string rep;
                AppendCodePointUtf8(0xFFFD, rep);
                pendingHighSurrogate = 0;
                feedUtf8(rep.data(), rep.size());
            }
            if (!failed && !carry.empty()) {
                if (detectedEncoding == BlitterEditorEncodingUTF16LE ||
                    detectedEncoding == BlitterEditorEncodingUTF16BE) {
                    std::string rep;
                    AppendCodePointUtf8(0xFFFD, rep);
                    feedUtf8(rep.data(), rep.size());
                } else {
                    const std::string utf8 = Latin1ToUtf8(carry.data(), carry.size());
                    feedUtf8(utf8.data(), utf8.size());
                }
                carry.clear();
            }
        }

        if (failed) {
            loader->Release();
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!weakSelf) {
                    return;
                }
                BlitterEditorLoadResult *res = [BlitterEditorLoadResult new];
                res.errorMessage = failureMessage ?: @"Failed to load file into editor.";
                completion(res);
            });
            return;
        }

        void *docPtr = loader->ConvertToDocument();
        dispatch_async(dispatch_get_main_queue(), ^{
            if (!weakSelf) {
                if (docPtr != nullptr) {
                    [sciView message:SCI_RELEASEDOCUMENT wParam:0 lParam:reinterpret_cast<sptr_t>(docPtr)];
                }
                return;
            }
            BlitterEditorLoadResult *res = [BlitterEditorLoadResult new];
            res.documentPointer = docPtr;
            res.isLargeFile = isLarge;
            res.eolMode = detectedEol;
            res.encoding = detectedEncoding;
            res.byteCount = totalRead;
            res.modificationDate = modDate;
            completion(res);
        });
    });
}

- (nullable NSString *)saveDocumentToPath:(NSString *)path {
    return [self saveDocumentToPath:path encoding:BlitterEditorEncodingUTF8];
}

- (nullable NSString *)saveDocumentToPath:(NSString *)path encoding:(BlitterEditorEncoding)encoding {
    NSString *err = [self saveCopyToPath:path encoding:encoding];
    if (err) {
        return err;
    }
    [_sciView message:SCI_SETSAVEPOINT wParam:0 lParam:0];
    return nil;
}

- (nullable NSString *)saveCopyToPath:(NSString *)path encoding:(BlitterEditorEncoding)encoding {
    const sptr_t length = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    const char *rawPtr = reinterpret_cast<const char *>([_sciView message:SCI_GETCHARACTERPOINTER wParam:0 lParam:0]);
    NSData *data = EncodeUtf8ForSaving(rawPtr, length > 0 ? static_cast<size_t>(length) : 0, encoding);
    NSError *error = nil;
    if (![data writeToFile:path options:NSDataWritingAtomic error:&error]) {
        return error.localizedDescription ?: @"Could not save file.";
    }
    return nil;
}

#pragma mark - Properties & Commands

- (NSString *)text {
    return [_sciView string] ?: @"";
}

- (void)setText:(NSString *)text {
    [_sciView setString:(text ?: @"")];
    [self updateLineNumberMarginWidth];
}

- (BOOL)isModified {
    return [_sciView message:SCI_GETMODIFY wParam:0 lParam:0] != 0;
}

- (NSInteger)lineCount {
    return static_cast<NSInteger>([_sciView message:SCI_GETLINECOUNT wParam:0 lParam:0]);
}

- (NSInteger)currentLine {
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    return static_cast<NSInteger>([_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(pos) lParam:0]) + 1;
}

- (NSInteger)currentColumn {
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    return static_cast<NSInteger>([_sciView message:SCI_GETCOLUMN wParam:static_cast<uptr_t>(pos) lParam:0]) + 1;
}

- (NSInteger)currentPosition {
    return static_cast<NSInteger>([_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0]);
}

- (NSInteger)selectionLength {
    const sptr_t start = [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
    const sptr_t end = [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0];
    return static_cast<NSInteger>(MAX(0, end - start));
}

- (NSInteger)selectionCount {
    return static_cast<NSInteger>([_sciView message:SCI_GETSELECTIONS wParam:0 lParam:0]);
}

- (NSString *)selectedText {
    return [_sciView selectedString] ?: @"";
}

- (NSString *)wordAtCaret {
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    const sptr_t start = [_sciView message:SCI_WORDSTARTPOSITION wParam:static_cast<uptr_t>(pos) lParam:1];
    const sptr_t end = [_sciView message:SCI_WORDENDPOSITION wParam:static_cast<uptr_t>(pos) lParam:1];
    if (end <= start) {
        return @"";
    }
    const sptr_t rawLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    const char *rawPtr = reinterpret_cast<const char *>([_sciView message:SCI_GETCHARACTERPOINTER wParam:0 lParam:0]);
    if (!rawPtr || end > rawLen) {
        return @"";
    }
    return [[NSString alloc] initWithBytes:(rawPtr + start)
                                    length:static_cast<NSUInteger>(end - start)
                                  encoding:NSUTF8StringEncoding] ?: @"";
}

- (NSString *)tokenAtCaret {
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    const sptr_t line = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(pos) lParam:0];
    const sptr_t lineStart = [_sciView message:SCI_POSITIONFROMLINE wParam:static_cast<uptr_t>(line) lParam:0];
    const sptr_t lineEnd = [_sciView message:SCI_GETLINEENDPOSITION wParam:static_cast<uptr_t>(line) lParam:0];
    if (lineEnd <= lineStart) {
        return @"";
    }
    const sptr_t rawLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    const char *rawPtr = reinterpret_cast<const char *>([_sciView message:SCI_GETCHARACTERPOINTER wParam:0 lParam:0]);
    if (!rawPtr || lineEnd > rawLen) {
        return @"";
    }
    auto isPathChar = [](unsigned char ch) -> bool {
        if (ch <= 0x20) return false;
        switch (ch) {
            case '"': case '\'': case '<': case '>': case '(': case ')':
            case '[': case ']': case '{': case '}': case ',': case ';':
            case '`':
                return false;
            default:
                return true;
        }
    };
    sptr_t start = MIN(pos, lineEnd);
    while (start > lineStart && isPathChar(static_cast<unsigned char>(rawPtr[start - 1]))) {
        --start;
    }
    sptr_t end = MIN(pos, lineEnd);
    while (end < lineEnd && isPathChar(static_cast<unsigned char>(rawPtr[end]))) {
        ++end;
    }
    if (end <= start) {
        return @"";
    }
    return [[NSString alloc] initWithBytes:(rawPtr + start)
                                    length:static_cast<NSUInteger>(end - start)
                                  encoding:NSUTF8StringEncoding] ?: @"";
}

- (NSInteger)eolMode {
    return static_cast<NSInteger>([_sciView message:SCI_GETEOLMODE wParam:0 lParam:0]);
}

- (void)setEolMode:(NSInteger)eolMode {
    [_sciView message:SCI_SETEOLMODE wParam:static_cast<uptr_t>(eolMode) lParam:0];
}

- (NSInteger)tabWidth {
    return static_cast<NSInteger>([_sciView message:SCI_GETTABWIDTH wParam:0 lParam:0]);
}

- (void)setTabWidth:(NSInteger)tabWidth {
    [_sciView message:SCI_SETTABWIDTH wParam:static_cast<uptr_t>(MAX(1, MIN(32, tabWidth))) lParam:0];
}

- (NSInteger)indentWidth {
    const NSInteger indent = static_cast<NSInteger>([_sciView message:SCI_GETINDENT wParam:0 lParam:0]);
    return indent > 0 ? indent : self.tabWidth;
}

- (void)setIndentWidth:(NSInteger)indentWidth {
    [_sciView message:SCI_SETINDENT wParam:static_cast<uptr_t>(MAX(1, MIN(32, indentWidth))) lParam:0];
}

- (BOOL)useTabs {
    return [_sciView message:SCI_GETUSETABS wParam:0 lParam:0] != 0;
}

- (void)setUseTabs:(BOOL)useTabs {
    [_sciView message:SCI_SETUSETABS wParam:(useTabs ? 1 : 0) lParam:0];
}

- (BOOL)autoIndent {
    return _autoIndentEnabled;
}

- (void)setAutoIndent:(BOOL)autoIndent {
    _autoIndentEnabled = autoIndent;
}

- (BOOL)readOnly {
    return [_sciView message:SCI_GETREADONLY wParam:0 lParam:0] != 0;
}

- (void)setReadOnly:(BOOL)readOnly {
    [_sciView message:SCI_SETREADONLY wParam:(readOnly ? 1 : 0) lParam:0];
}

- (BOOL)wordWrap {
    return [_sciView message:SCI_GETWRAPMODE wParam:0 lParam:0] != SC_WRAP_NONE;
}

- (void)setWordWrap:(BOOL)wordWrap {
    [_sciView message:SCI_SETWRAPMODE wParam:(wordWrap ? SC_WRAP_WORD : SC_WRAP_NONE) lParam:0];
}

- (BOOL)showWhitespace {
    return [_sciView message:SCI_GETVIEWWS wParam:0 lParam:0] != SCWS_INVISIBLE;
}

- (void)setShowWhitespace:(BOOL)showWhitespace {
    [_sciView message:SCI_SETVIEWWS wParam:(showWhitespace ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE) lParam:0];
}

- (BOOL)showEOL {
    return [_sciView message:SCI_GETVIEWEOL wParam:0 lParam:0] != 0;
}

- (void)setShowEOL:(BOOL)showEOL {
    [_sciView message:SCI_SETVIEWEOL wParam:(showEOL ? 1 : 0) lParam:0];
}

- (BOOL)showLineNumbers {
    return _lineNumbersVisible;
}

- (void)setShowLineNumbers:(BOOL)showLineNumbers {
    _lineNumbersVisible = showLineNumbers;
    [self updateLineNumberMarginWidth];
}

- (BOOL)showIndentationGuides {
    return [_sciView message:SCI_GETINDENTATIONGUIDES wParam:0 lParam:0] != SC_IV_NONE;
}

- (void)setShowIndentationGuides:(BOOL)showIndentationGuides {
    [_sciView message:SCI_SETINDENTATIONGUIDES wParam:(showIndentationGuides ? SC_IV_LOOKBOTH : SC_IV_NONE) lParam:0];
}

- (BOOL)showFoldMargin {
    return _foldMarginVisible;
}

- (void)setShowFoldMargin:(BOOL)showFoldMargin {
    _foldMarginVisible = showFoldMargin;
    [_sciView message:SCI_SETMARGINWIDTHN wParam:2 lParam:(showFoldMargin && !self.isLargeFileMode ? 14 : 0)];
}

- (BOOL)showLongLineGuide {
    return [_sciView message:SCI_GETEDGEMODE wParam:0 lParam:0] != EDGE_NONE;
}

- (void)setShowLongLineGuide:(BOOL)showLongLineGuide {
    [_sciView message:SCI_SETEDGEMODE wParam:(showLongLineGuide ? EDGE_LINE : EDGE_NONE) lParam:0];
}

- (NSInteger)longLineColumn {
    return static_cast<NSInteger>([_sciView message:SCI_GETEDGECOLUMN wParam:0 lParam:0]);
}

- (void)setLongLineColumn:(NSInteger)longLineColumn {
    [_sciView message:SCI_SETEDGECOLUMN wParam:static_cast<uptr_t>(MAX(20, MIN(500, longLineColumn))) lParam:0];
}

- (NSInteger)zoomLevel {
    return static_cast<NSInteger>([_sciView message:SCI_GETZOOM wParam:0 lParam:0]);
}

- (NSString *)currentStyleFontName {
    sptr_t len = [_sciView message:SCI_STYLEGETFONT wParam:STYLE_DEFAULT lParam:0];
    if (len <= 0) {
        return @"";
    }
    std::string buf(static_cast<size_t>(len) + 1, '\0');
    [_sciView message:SCI_STYLEGETFONT wParam:STYLE_DEFAULT lParam:reinterpret_cast<sptr_t>(buf.data())];
    return [NSString stringWithUTF8String:buf.c_str()] ?: @"";
}

- (void)setSavePoint {
    [_sciView message:SCI_SETSAVEPOINT wParam:0 lParam:0];
}

- (void)emptyUndoBuffer {
    [_sciView message:SCI_EMPTYUNDOBUFFER wParam:0 lParam:0];
}

- (void)gotoLine:(NSInteger)oneBasedLine {
    [self gotoLine:oneBasedLine column:1];
}

- (void)gotoLine:(NSInteger)oneBasedLine column:(NSInteger)oneBasedColumn {
    const NSInteger maxLine = MAX(1, self.lineCount);
    const NSInteger clampedLine = MIN(MAX(1, oneBasedLine), maxLine);
    const sptr_t zeroBased = static_cast<sptr_t>(clampedLine - 1);
    [_sciView message:SCI_ENSUREVISIBLEENFORCEPOLICY wParam:static_cast<uptr_t>(zeroBased) lParam:0];
    if (oneBasedColumn > 1) {
        const sptr_t targetPos = [_sciView message:SCI_FINDCOLUMN
                                            wParam:static_cast<uptr_t>(zeroBased)
                                            lParam:static_cast<sptr_t>(oneBasedColumn - 1)];
        [_sciView message:SCI_GOTOPOS wParam:static_cast<uptr_t>(targetPos) lParam:0];
    } else {
        [_sciView message:SCI_GOTOLINE wParam:static_cast<uptr_t>(zeroBased) lParam:0];
    }
    [_sciView message:SCI_VERTICALCENTRECARET wParam:0 lParam:0];
}

- (void)focusEditor {
    [self.window makeFirstResponder:[_sciView content]];
}

- (void)zoomInEditor { [_sciView message:SCI_ZOOMIN wParam:0 lParam:0]; }
- (void)zoomOutEditor { [_sciView message:SCI_ZOOMOUT wParam:0 lParam:0]; }
- (void)resetZoomEditor { [_sciView message:SCI_SETZOOM wParam:0 lParam:0]; }
- (void)undoEditor { [_sciView message:SCI_UNDO wParam:0 lParam:0]; }
- (void)redoEditor { [_sciView message:SCI_REDO wParam:0 lParam:0]; }
- (void)cutEditor { [_sciView message:SCI_CUT wParam:0 lParam:0]; }
- (void)copyEditor { [_sciView message:SCI_COPY wParam:0 lParam:0]; }
- (void)pasteEditor { [_sciView message:SCI_PASTE wParam:0 lParam:0]; }
- (void)selectAllEditor { [_sciView message:SCI_SELECTALL wParam:0 lParam:0]; }

#pragma mark - Lexer & Theme

- (void)applyLexerNamed:(NSString *)lexerName {
    const std::string name = (lexerName.length > 0) ? std::string(lexerName.UTF8String) : "null";
    Scintilla::ILexer5 *lexer = CreateLexer(name.c_str());
    if (!lexer) {
        lexer = CreateLexer("null");
    }
    if (lexer) {
        [_sciView message:SCI_SETILEXER wParam:0 lParam:reinterpret_cast<sptr_t>(lexer)];
    }
    [_sciView message:SCI_SETPROPERTY wParam:reinterpret_cast<uptr_t>("fold") lParam:reinterpret_cast<sptr_t>("1")];
    [_sciView message:SCI_SETPROPERTY wParam:reinterpret_cast<uptr_t>("fold.compact") lParam:reinterpret_cast<sptr_t>("0")];
    [_sciView message:SCI_SETPROPERTY wParam:reinterpret_cast<uptr_t>("fold.comment") lParam:reinterpret_cast<sptr_t>("1")];
    [_sciView message:SCI_SETPROPERTY wParam:reinterpret_cast<uptr_t>("fold.preprocessor") lParam:reinterpret_cast<sptr_t>("1")];

    ScintillaView *sci = self.sciView;
    auto setKeywords = ^(int setIndex, const char *words) {
        [sci message:SCI_SETKEYWORDS wParam:static_cast<uptr_t>(setIndex) lParam:reinterpret_cast<sptr_t>(words)];
    };

    if (name == "cpp") {
        setKeywords(0,
            "alignas alignof auto bool break case catch char char8_t char16_t char32_t class const consteval "
            "constexpr constinit continue decltype default delete do double else enum explicit export extern "
            "false float for friend func goto guard if import in init inline int let long mutable namespace "
            "new nil noexcept nullptr operator override private protocol protected public register return "
            "self Self short signed sizeof static static_assert static_cast struct switch template this throw "
            "throws true try typedef typeid typename union unsigned using var virtual void volatile where while");
        setKeywords(1,
            "uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t size_t ptrdiff_t "
            "String Int Double Bool Array Dictionary Set Optional MainActor Sendable NSView NSWindow "
            "string string_view wstring wstring_view vector unique_ptr shared_ptr optional std");
    } else if (name == "python") {
        setKeywords(0,
            "False None True and as assert async await break class continue def del elif else except finally "
            "for from global if import in is lambda nonlocal not or pass raise return try while with yield");
    } else if (name == "rust") {
        setKeywords(0,
            "as async await break const continue crate dyn else enum extern false fn for if impl in let loop "
            "match mod move mut pub ref return self Self static struct super trait true type unsafe use where while");
        setKeywords(1,
            "bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 usize String Vec Option Result Box");
    } else if (name == "json") {
        setKeywords(0, "true false null");
    } else if (name == "yaml") {
        setKeywords(0, "true false yes no on off null");
    } else if (name == "toml") {
        setKeywords(0, "true false");
    } else if (name == "powershell") {
        setKeywords(0,
            "begin break catch class continue data do dynamicparam else elseif end enum exit filter finally for "
            "foreach from function hidden if in param process return switch throw trap try until using while");
    }
}

- (void)applyBase16Palette:(NSArray<NSNumber *> *)rgb16
                  fontName:(NSString *)fontName
                  fontSize:(NSInteger)fontSize
                 lexerName:(NSString *)lexerName
               isLargeFile:(BOOL)isLargeFile {
    if (rgb16.count < 16) {
        return;
    }
    self.isLargeFileMode = isLargeFile;
    uint32_t base[16];
    for (int i = 0; i < 16; ++i) {
        base[i] = rgb16[i].unsignedIntValue;
    }

    ScintillaView *sci = self.sciView;
    auto setFore = ^(int style, uint32_t rgb) {
        [sci message:SCI_STYLESETFORE wParam:static_cast<uptr_t>(style) lParam:RgbToSci(rgb)];
    };
    auto setBack = ^(int style, uint32_t rgb) {
        [sci message:SCI_STYLESETBACK wParam:static_cast<uptr_t>(style) lParam:RgbToSci(rgb)];
    };
    auto setBold = ^(int style, BOOL bold) {
        [sci message:SCI_STYLESETBOLD wParam:static_cast<uptr_t>(style) lParam:(bold ? 1 : 0)];
    };
    auto setItalic = ^(int style, BOOL italic) {
        [sci message:SCI_STYLESETITALIC wParam:static_cast<uptr_t>(style) lParam:(italic ? 1 : 0)];
    };

    const char *font = (fontName.length > 0) ? fontName.UTF8String : "Menlo";
    [_sciView message:SCI_STYLESETFONT wParam:STYLE_DEFAULT lParam:reinterpret_cast<sptr_t>(font)];
    [_sciView message:SCI_STYLESETSIZE wParam:STYLE_DEFAULT lParam:MAX(8, fontSize)];
    setFore(STYLE_DEFAULT, base[0x05]);
    setBack(STYLE_DEFAULT, base[0x00]);
    [_sciView message:SCI_STYLECLEARALL wParam:0 lParam:0];

    setFore(STYLE_LINENUMBER, base[0x03]);
    setBack(STYLE_LINENUMBER, base[0x01]);
    setFore(STYLE_INDENTGUIDE, base[0x02]);
    setBack(STYLE_INDENTGUIDE, base[0x00]);
    setFore(STYLE_BRACELIGHT, base[0x0A]);
    setBack(STYLE_BRACELIGHT, base[0x02]);
    setBold(STYLE_BRACELIGHT, YES);
    setFore(STYLE_BRACEBAD, base[0x08]);
    setBack(STYLE_BRACEBAD, base[0x02]);

    [_sciView message:SCI_SETELEMENTCOLOUR wParam:SC_ELEMENT_CARET lParam:RgbaToSci(base[0x05], 0xFF)];
    [_sciView message:SCI_SETCARETWIDTH wParam:2 lParam:0];
    [_sciView message:SCI_SETCARETLINEVISIBLE wParam:1 lParam:0];
    [_sciView message:SCI_SETCARETLINELAYER wParam:SC_LAYER_UNDER_TEXT lParam:0];
    [_sciView message:SCI_SETELEMENTCOLOUR wParam:SC_ELEMENT_CARET_LINE_BACK lParam:RgbaToSci(base[0x01], 0xCC)];

    [_sciView message:SCI_SETSELECTIONLAYER wParam:SC_LAYER_UNDER_TEXT lParam:0];
    [_sciView message:SCI_SETELEMENTCOLOUR wParam:SC_ELEMENT_SELECTION_BACK lParam:RgbaToSci(base[0x0D], 0x55)];
    [_sciView message:SCI_SETELEMENTCOLOUR wParam:SC_ELEMENT_SELECTION_INACTIVE_BACK lParam:RgbaToSci(base[0x02], 0x88)];
    [_sciView message:SCI_SETFOLDMARGINCOLOUR wParam:1 lParam:RgbToSci(base[0x01])];
    [_sciView message:SCI_SETFOLDMARGINHICOLOUR wParam:1 lParam:RgbToSci(base[0x01])];
    [_sciView message:SCI_SETEDGECOLOUR wParam:RgbToSci(base[0x02]) lParam:0];
    [_sciView message:SCI_INDICSETFORE wParam:kMarkIndicator lParam:RgbToSci(base[0x0A])];
    [_sciView message:SCI_MARKERSETFORE wParam:kBookmarkMarker lParam:RgbToSci(base[0x0D])];
    [_sciView message:SCI_MARKERSETBACK wParam:kBookmarkMarker lParam:RgbToSci(base[0x0D])];
    static const int foldMarkers[7] = {
        SC_MARKNUM_FOLDEROPEN, SC_MARKNUM_FOLDER, SC_MARKNUM_FOLDERSUB, SC_MARKNUM_FOLDERTAIL,
        SC_MARKNUM_FOLDEREND, SC_MARKNUM_FOLDEROPENMID, SC_MARKNUM_FOLDERMIDTAIL
    };
    for (int i = 0; i < 7; ++i) {
        [_sciView message:SCI_MARKERSETFORE wParam:static_cast<uptr_t>(foldMarkers[i]) lParam:RgbToSci(base[0x01])];
        [_sciView message:SCI_MARKERSETBACK wParam:static_cast<uptr_t>(foldMarkers[i]) lParam:RgbToSci(base[0x03])];
    }

    if (isLargeFile) {
        [_sciView message:SCI_SETMARGINWIDTHN wParam:2 lParam:0];
        [_sciView message:SCI_SETWRAPMODE wParam:SC_WRAP_NONE lParam:0];
        [self applyLexerNamed:@"null"];
        [self updateLineNumberMarginWidth];
        return;
    }

    [_sciView message:SCI_SETMARGINWIDTHN wParam:2 lParam:(_foldMarginVisible ? 14 : 0)];
    [self applyLexerNamed:lexerName];

    const std::string lex = (lexerName.length > 0) ? std::string(lexerName.UTF8String) : "null";
    if (lex == "cpp") {
        setFore(SCE_C_COMMENT, base[0x03]); setItalic(SCE_C_COMMENT, YES);
        setFore(SCE_C_COMMENTLINE, base[0x03]); setItalic(SCE_C_COMMENTLINE, YES);
        setFore(SCE_C_COMMENTDOC, base[0x03]);
        setFore(SCE_C_NUMBER, base[0x09]);
        setFore(SCE_C_WORD, base[0x0E]);
        setFore(SCE_C_WORD2, base[0x0A]);
        setFore(SCE_C_STRING, base[0x0B]);
        setFore(SCE_C_CHARACTER, base[0x0B]);
        setFore(SCE_C_STRINGRAW, base[0x0B]);
        setFore(SCE_C_PREPROCESSOR, base[0x08]);
        setFore(SCE_C_OPERATOR, base[0x0C]);
        setFore(SCE_C_IDENTIFIER, base[0x05]);
    } else if (lex == "rust") {
        setFore(SCE_RUST_COMMENTBLOCK, base[0x03]);
        setFore(SCE_RUST_COMMENTLINE, base[0x03]); setItalic(SCE_RUST_COMMENTLINE, YES);
        setFore(SCE_RUST_NUMBER, base[0x09]);
        setFore(SCE_RUST_WORD, base[0x0E]);
        setFore(SCE_RUST_WORD2, base[0x0A]);
        setFore(SCE_RUST_STRING, base[0x0B]);
        setFore(SCE_RUST_STRINGR, base[0x0B]);
        setFore(SCE_RUST_CHARACTER, base[0x0B]);
        setFore(SCE_RUST_OPERATOR, base[0x0C]);
        setFore(SCE_RUST_MACRO, base[0x08]);
        setFore(SCE_RUST_LIFETIME, base[0x0D]);
    } else if (lex == "python") {
        setFore(SCE_P_COMMENTLINE, base[0x03]); setItalic(SCE_P_COMMENTLINE, YES);
        setFore(SCE_P_COMMENTBLOCK, base[0x03]);
        setFore(SCE_P_NUMBER, base[0x09]);
        setFore(SCE_P_STRING, base[0x0B]);
        setFore(SCE_P_CHARACTER, base[0x0B]);
        setFore(SCE_P_TRIPLE, base[0x0B]);
        setFore(SCE_P_TRIPLEDOUBLE, base[0x0B]);
        setFore(SCE_P_WORD, base[0x0E]);
        setFore(SCE_P_WORD2, base[0x0A]);
        setFore(SCE_P_CLASSNAME, base[0x0A]);
        setFore(SCE_P_DEFNAME, base[0x0D]);
        setFore(SCE_P_OPERATOR, base[0x0C]);
        setFore(SCE_P_DECORATOR, base[0x08]);
    } else if (lex == "json") {
        setFore(SCE_JSON_NUMBER, base[0x09]);
        setFore(SCE_JSON_STRING, base[0x0B]);
        setFore(SCE_JSON_PROPERTYNAME, base[0x0D]);
        setFore(SCE_JSON_KEYWORD, base[0x0E]);
        setFore(SCE_JSON_OPERATOR, base[0x0C]);
        setFore(SCE_JSON_LINECOMMENT, base[0x03]);
        setFore(SCE_JSON_BLOCKCOMMENT, base[0x03]);
    } else if (lex == "yaml") {
        setFore(SCE_YAML_COMMENT, base[0x03]); setItalic(SCE_YAML_COMMENT, YES);
        setFore(SCE_YAML_IDENTIFIER, base[0x0D]);
        setFore(SCE_YAML_KEYWORD, base[0x0E]);
        setFore(SCE_YAML_NUMBER, base[0x09]);
        setFore(SCE_YAML_TEXT, base[0x0B]);
        setFore(SCE_YAML_OPERATOR, base[0x0C]);
    } else if (lex == "markdown") {
        setFore(SCE_MARKDOWN_HEADER1, base[0x0D]); setBold(SCE_MARKDOWN_HEADER1, YES);
        setFore(SCE_MARKDOWN_HEADER2, base[0x0D]); setBold(SCE_MARKDOWN_HEADER2, YES);
        setFore(SCE_MARKDOWN_HEADER3, base[0x0A]);
        setFore(SCE_MARKDOWN_STRONG1, base[0x09]); setBold(SCE_MARKDOWN_STRONG1, YES);
        setFore(SCE_MARKDOWN_EM1, base[0x0E]); setItalic(SCE_MARKDOWN_EM1, YES);
        setFore(SCE_MARKDOWN_CODE, base[0x0B]);
        setFore(SCE_MARKDOWN_CODE2, base[0x0B]);
        setFore(SCE_MARKDOWN_CODEBK, base[0x0B]);
        setFore(SCE_MARKDOWN_LINK, base[0x0C]);
    } else if (lex == "xml" || lex == "hypertext") {
        setFore(SCE_H_TAG, base[0x08]);
        setFore(SCE_H_TAGUNKNOWN, base[0x08]);
        setFore(SCE_H_ATTRIBUTE, base[0x0A]);
        setFore(SCE_H_ATTRIBUTEUNKNOWN, base[0x0A]);
        setFore(SCE_H_DOUBLESTRING, base[0x0B]);
        setFore(SCE_H_SINGLESTRING, base[0x0B]);
        setFore(SCE_H_COMMENT, base[0x03]); setItalic(SCE_H_COMMENT, YES);
        setFore(SCE_H_NUMBER, base[0x09]);
    } else if (lex == "toml") {
        setFore(SCE_TOML_COMMENT, base[0x03]); setItalic(SCE_TOML_COMMENT, YES);
        setFore(SCE_TOML_IDENTIFIER, base[0x0D]);
        setFore(SCE_TOML_KEYWORD, base[0x0E]);
        setFore(SCE_TOML_NUMBER, base[0x09]);
        setFore(SCE_TOML_TABLE, base[0x0A]);
        setFore(SCE_TOML_STRING_SQ, base[0x0B]);
        setFore(SCE_TOML_STRING_DQ, base[0x0B]);
        setFore(SCE_TOML_OPERATOR, base[0x0C]);
    } else if (lex == "powershell") {
        setFore(SCE_POWERSHELL_COMMENT, base[0x03]);
        setFore(SCE_POWERSHELL_COMMENTSTREAM, base[0x03]);
        setFore(SCE_POWERSHELL_NUMBER, base[0x09]);
        setFore(SCE_POWERSHELL_STRING, base[0x0B]);
        setFore(SCE_POWERSHELL_CHARACTER, base[0x0B]);
        setFore(SCE_POWERSHELL_VARIABLE, base[0x08]);
        setFore(SCE_POWERSHELL_KEYWORD, base[0x0E]);
        setFore(SCE_POWERSHELL_CMDLET, base[0x0D]);
        setFore(SCE_POWERSHELL_OPERATOR, base[0x0C]);
    } else if (lex == "diff") {
        setFore(SCE_DIFF_ADDED, base[0x0B]);
        setFore(SCE_DIFF_DELETED, base[0x08]);
        setFore(SCE_DIFF_POSITION, base[0x0D]);
        setFore(SCE_DIFF_HEADER, base[0x0A]);
        setFore(SCE_DIFF_COMMENT, base[0x03]);
    } else if (lex == "bash") {
        setFore(SCE_SH_COMMENTLINE, base[0x03]); setItalic(SCE_SH_COMMENTLINE, YES);
        setFore(SCE_SH_NUMBER, base[0x09]);
        setFore(SCE_SH_WORD, base[0x0E]);
        setFore(SCE_SH_STRING, base[0x0B]);
        setFore(SCE_SH_CHARACTER, base[0x0B]);
        setFore(SCE_SH_OPERATOR, base[0x0C]);
        setFore(SCE_SH_SCALAR, base[0x08]);
        setFore(SCE_SH_PARAM, base[0x0D]);
    }

    [_sciView message:SCI_COLOURISE wParam:0 lParam:-1];
    [self updateLineNumberMarginWidth];
}

#pragma mark - Find / Replace / Mark All

- (BOOL)findNext:(NSString *)query
       matchCase:(BOOL)matchCase
       wholeWord:(BOOL)wholeWord
           regex:(BOOL)regex
       backslash:(BOOL)backslash
            wrap:(BOOL)wrap
     inSelection:(BOOL)inSelection
         reverse:(BOOL)reverse {
    if (query.length == 0) {
        return NO;
    }
    std::string pattern(query.UTF8String);
    if (backslash && !regex) {
        pattern = UnescapeBackslashes(pattern);
    }
    const int flags = BuildSearchFlags(matchCase, wholeWord, regex);
    const sptr_t docLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    const sptr_t selStart = [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
    const sptr_t selEnd = [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0];

    ScintillaView *sci = self.sciView;
    __block sptr_t foundStart = 0;
    __block sptr_t foundEnd = 0;
    BOOL (^searchRange)(sptr_t, sptr_t) = ^BOOL(sptr_t start, sptr_t end) {
        [sci message:SCI_SETSEARCHFLAGS wParam:static_cast<uptr_t>(flags) lParam:0];
        [sci message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(start) lParam:0];
        [sci message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(end) lParam:0];
        const sptr_t found = [sci message:SCI_SEARCHINTARGET
                                   wParam:static_cast<uptr_t>(pattern.size())
                                   lParam:reinterpret_cast<sptr_t>(pattern.c_str())];
        if (found >= 0) {
            const sptr_t matchStart = [sci message:SCI_GETTARGETSTART wParam:0 lParam:0];
            const sptr_t matchEnd = [sci message:SCI_GETTARGETEND wParam:0 lParam:0];
            const sptr_t line = [sci message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(matchStart) lParam:0];
            [sci message:SCI_ENSUREVISIBLEENFORCEPOLICY wParam:static_cast<uptr_t>(line) lParam:0];
            [sci message:SCI_SETSEL wParam:static_cast<uptr_t>(matchStart) lParam:matchEnd];
            [sci message:SCI_SCROLLCARET wParam:0 lParam:0];
            foundStart = matchStart;
            foundEnd = matchEnd;
            return YES;
        }
        return NO;
    };

    if (inSelection) {
        const BOOL continuing = (_selectionSearchEnd > _selectionSearchStart &&
                                 selStart == _lastSelectionMatchStart &&
                                 selEnd == _lastSelectionMatchEnd &&
                                 selStart >= _selectionSearchStart &&
                                 selEnd <= _selectionSearchEnd);
        if (!continuing) {
            _selectionSearchStart = selStart;
            _selectionSearchEnd = selEnd;
            _lastSelectionMatchStart = 0;
            _lastSelectionMatchEnd = 0;
        }
        if (_selectionSearchStart >= _selectionSearchEnd) {
            return NO;
        }
        BOOL matched = NO;
        if (!continuing) {
            matched = reverse ? searchRange(_selectionSearchEnd, _selectionSearchStart)
                              : searchRange(_selectionSearchStart, _selectionSearchEnd);
        } else if (reverse) {
            matched = searchRange(selStart, _selectionSearchStart) ||
                      (wrap && searchRange(_selectionSearchEnd, selStart));
        } else {
            matched = searchRange(selEnd, _selectionSearchEnd) ||
                      (wrap && searchRange(_selectionSearchStart, selEnd));
        }
        if (matched) {
            _lastSelectionMatchStart = foundStart;
            _lastSelectionMatchEnd = foundEnd;
        }
        return matched;
    }

    _selectionSearchStart = 0;
    _selectionSearchEnd = 0;
    _lastSelectionMatchStart = 0;
    _lastSelectionMatchEnd = 0;
    if (reverse) {
        if (searchRange(selStart, 0)) return YES;
        if (wrap && searchRange(docLen, selStart)) return YES;
        return NO;
    } else {
        if (searchRange(selEnd, docLen)) return YES;
        if (wrap && searchRange(0, selEnd)) return YES;
        return NO;
    }
}

- (BOOL)replaceSelectionWith:(NSString *)replacement
                       regex:(BOOL)regex
                   backslash:(BOOL)backslash {
    const sptr_t selStart = [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
    const sptr_t selEnd = [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0];
    if (selStart == selEnd) {
        return NO;
    }
    std::string rep(replacement ? replacement.UTF8String : "");
    if (backslash && !regex) {
        rep = UnescapeBackslashes(rep);
    }
    [_sciView message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(selStart) lParam:0];
    [_sciView message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(selEnd) lParam:0];
    const unsigned int msg = regex ? SCI_REPLACETARGETRE : SCI_REPLACETARGET;
    const sptr_t inserted = [_sciView message:msg wParam:static_cast<uptr_t>(rep.size()) lParam:reinterpret_cast<sptr_t>(rep.c_str())];
    [_sciView message:SCI_SETSEL wParam:static_cast<uptr_t>(selStart) lParam:selStart + inserted];
    return YES;
}

- (NSInteger)replaceAll:(NSString *)query
                   with:(NSString *)replacement
              matchCase:(BOOL)matchCase
              wholeWord:(BOOL)wholeWord
                  regex:(BOOL)regex
              backslash:(BOOL)backslash
            inSelection:(BOOL)inSelection {
    if (query.length == 0) {
        return 0;
    }
    std::string pattern(query.UTF8String);
    std::string rep(replacement ? replacement.UTF8String : "");
    if (backslash && !regex) {
        pattern = UnescapeBackslashes(pattern);
        rep = UnescapeBackslashes(rep);
    }
    const int flags = BuildSearchFlags(matchCase, wholeWord, regex);
    const sptr_t docLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    sptr_t pos = inSelection ? [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0] : 0;
    sptr_t endPos = inSelection ? [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0] : docLen;

    NSInteger count = 0;
    [_sciView message:SCI_BEGINUNDOACTION wParam:0 lParam:0];
    [_sciView message:SCI_SETSEARCHFLAGS wParam:static_cast<uptr_t>(flags) lParam:0];
    const unsigned int replaceMsg = regex ? SCI_REPLACETARGETRE : SCI_REPLACETARGET;

    while (pos < endPos) {
        [_sciView message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(pos) lParam:0];
        [_sciView message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(endPos) lParam:0];
        const sptr_t found = [_sciView message:SCI_SEARCHINTARGET
                                        wParam:static_cast<uptr_t>(pattern.size())
                                        lParam:reinterpret_cast<sptr_t>(pattern.c_str())];
        if (found < 0) {
            break;
        }
        const sptr_t matchStart = [_sciView message:SCI_GETTARGETSTART wParam:0 lParam:0];
        const sptr_t matchEnd = [_sciView message:SCI_GETTARGETEND wParam:0 lParam:0];
        const sptr_t inserted = [_sciView message:replaceMsg
                                           wParam:static_cast<uptr_t>(rep.size())
                                           lParam:reinterpret_cast<sptr_t>(rep.c_str())];
        const sptr_t delta = inserted - (matchEnd - matchStart);
        endPos += delta;
        pos = (matchEnd == matchStart) ? (matchStart + MAX(1, inserted)) : (matchStart + inserted);
        count += 1;
    }

    [_sciView message:SCI_ENDUNDOACTION wParam:0 lParam:0];
    return count;
}

- (NSInteger)markAll:(NSString *)query
           matchCase:(BOOL)matchCase
           wholeWord:(BOOL)wholeWord
               regex:(BOOL)regex
           backslash:(BOOL)backslash {
    [self clearMarks];
    if (query.length == 0) {
        return 0;
    }
    std::string pattern(query.UTF8String);
    if (backslash && !regex) {
        pattern = UnescapeBackslashes(pattern);
    }
    const int flags = BuildSearchFlags(matchCase, wholeWord, regex);
    const sptr_t docLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    sptr_t pos = 0;
    NSInteger count = 0;

    [_sciView message:SCI_SETINDICATORCURRENT wParam:kMarkIndicator lParam:0];
    [_sciView message:SCI_SETSEARCHFLAGS wParam:static_cast<uptr_t>(flags) lParam:0];

    while (pos < docLen) {
        [_sciView message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(pos) lParam:0];
        [_sciView message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(docLen) lParam:0];
        const sptr_t found = [_sciView message:SCI_SEARCHINTARGET
                                        wParam:static_cast<uptr_t>(pattern.size())
                                        lParam:reinterpret_cast<sptr_t>(pattern.c_str())];
        if (found < 0) {
            break;
        }
        const sptr_t matchStart = [_sciView message:SCI_GETTARGETSTART wParam:0 lParam:0];
        const sptr_t matchEnd = [_sciView message:SCI_GETTARGETEND wParam:0 lParam:0];
        const sptr_t matchLen = MAX(1, matchEnd - matchStart);
        [_sciView message:SCI_INDICATORFILLRANGE wParam:static_cast<uptr_t>(matchStart) lParam:matchLen];
        pos = matchStart + matchLen;
        count += 1;
    }
    return count;
}

- (void)clearMarks {
    const sptr_t docLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    [_sciView message:SCI_SETINDICATORCURRENT wParam:kMarkIndicator lParam:0];
    [_sciView message:SCI_INDICATORCLEARRANGE wParam:0 lParam:docLen];
}

#pragma mark - Incremental Search, Bookmarks, Brace Match & Multi-Selection (#152)

- (BOOL)incrementalFind:(NSString *)query
           fromPosition:(NSInteger)startPos
              matchCase:(BOOL)matchCase
                   wrap:(BOOL)wrap {
    if (query.length == 0) {
        return NO;
    }
    const std::string pattern(query.UTF8String);
    const sptr_t docLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    const sptr_t clampedStart = MIN(MAX(static_cast<sptr_t>(0), static_cast<sptr_t>(startPos)), docLen);
    const int flags = matchCase ? SCFIND_MATCHCASE : 0;

    ScintillaView *sci = self.sciView;
    BOOL (^searchRange)(sptr_t, sptr_t) = ^BOOL(sptr_t from, sptr_t to) {
        [sci message:SCI_SETSEARCHFLAGS wParam:static_cast<uptr_t>(flags) lParam:0];
        [sci message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(from) lParam:0];
        [sci message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(to) lParam:0];
        const sptr_t found = [sci message:SCI_SEARCHINTARGET
                                   wParam:static_cast<uptr_t>(pattern.size())
                                   lParam:reinterpret_cast<sptr_t>(pattern.c_str())];
        if (found >= 0) {
            const sptr_t matchStart = [sci message:SCI_GETTARGETSTART wParam:0 lParam:0];
            const sptr_t matchEnd = [sci message:SCI_GETTARGETEND wParam:0 lParam:0];
            const sptr_t line = [sci message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(matchStart) lParam:0];
            [sci message:SCI_ENSUREVISIBLEENFORCEPOLICY wParam:static_cast<uptr_t>(line) lParam:0];
            [sci message:SCI_SETSEL wParam:static_cast<uptr_t>(matchStart) lParam:matchEnd];
            [sci message:SCI_SCROLLCARET wParam:0 lParam:0];
            return YES;
        }
        return NO;
    };

    if (searchRange(clampedStart, docLen)) {
        return YES;
    }
    if (wrap && clampedStart > 0 && searchRange(0, docLen)) {
        return YES;
    }
    return NO;
}

- (void)toggleBookmarkAtZeroBasedLine:(sptr_t)line {
    if (line < 0) return;
    const sptr_t state = [_sciView message:SCI_MARKERGET wParam:static_cast<uptr_t>(line) lParam:0];
    if ((static_cast<unsigned int>(state) & kBookmarkMask) != 0) {
        [_sciView message:SCI_MARKERDELETE wParam:static_cast<uptr_t>(line) lParam:kBookmarkMarker];
    } else {
        [_sciView message:SCI_MARKERADD wParam:static_cast<uptr_t>(line) lParam:kBookmarkMarker];
    }
}

- (void)toggleBookmark {
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    const sptr_t line = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(pos) lParam:0];
    [self toggleBookmarkAtZeroBasedLine:line];
}

- (BOOL)hasBookmarkOnLine:(NSInteger)oneBasedLine {
    if (oneBasedLine < 1) return NO;
    const sptr_t state = [_sciView message:SCI_MARKERGET wParam:static_cast<uptr_t>(oneBasedLine - 1) lParam:0];
    return (static_cast<unsigned int>(state) & kBookmarkMask) != 0;
}

- (BOOL)stepBookmarkForward:(BOOL)forward select:(BOOL)select {
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    const sptr_t line = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(pos) lParam:0];
    const sptr_t anchor = [_sciView message:SCI_GETANCHOR wParam:0 lParam:0];
    const unsigned int msg = forward ? SCI_MARKERNEXT : SCI_MARKERPREVIOUS;
    const sptr_t startLine = forward ? (line + 1) : (line - 1);
    const sptr_t retryLine = forward ? 0 : ([_sciView message:SCI_GETLINECOUNT wParam:0 lParam:0] - 1);

    sptr_t nextLine = (startLine >= 0)
        ? [_sciView message:msg wParam:static_cast<uptr_t>(startLine) lParam:kBookmarkMask]
        : -1;
    if (nextLine < 0 && retryLine >= 0) {
        nextLine = [_sciView message:msg wParam:static_cast<uptr_t>(retryLine) lParam:kBookmarkMask];
    }
    if (nextLine < 0 || nextLine == line) {
        return NO;
    }
    [_sciView message:SCI_ENSUREVISIBLEENFORCEPOLICY wParam:static_cast<uptr_t>(nextLine) lParam:0];
    [_sciView message:SCI_GOTOLINE wParam:static_cast<uptr_t>(nextLine) lParam:0];
    if (select) {
        [_sciView message:SCI_SETANCHOR wParam:static_cast<uptr_t>(anchor) lParam:0];
    }
    [_sciView message:SCI_VERTICALCENTRECARET wParam:0 lParam:0];
    return YES;
}

- (BOOL)nextBookmarkSelect:(BOOL)select {
    return [self stepBookmarkForward:YES select:select];
}

- (BOOL)previousBookmarkSelect:(BOOL)select {
    return [self stepBookmarkForward:NO select:select];
}

- (void)clearAllBookmarks {
    [_sciView message:SCI_MARKERDELETEALL wParam:kBookmarkMarker lParam:0];
}

- (NSInteger)selectAllBookmarks {
    std::vector<sptr_t> bookmarkedLines;
    sptr_t line = -1;
    while ((line = [_sciView message:SCI_MARKERNEXT
                              wParam:static_cast<uptr_t>(line + 1)
                              lParam:kBookmarkMask]) >= 0) {
        bookmarkedLines.push_back(line);
    }
    for (size_t i = 0; i < bookmarkedLines.size(); ++i) {
        const sptr_t start = [_sciView message:SCI_POSITIONFROMLINE
                                        wParam:static_cast<uptr_t>(bookmarkedLines[i])
                                        lParam:0];
        const sptr_t end = [_sciView message:SCI_POSITIONFROMLINE
                                      wParam:static_cast<uptr_t>(bookmarkedLines[i] + 1)
                                      lParam:0];
        if (i == 0) {
            [_sciView message:SCI_SETSELECTION wParam:static_cast<uptr_t>(end) lParam:start];
        } else {
            [_sciView message:SCI_ADDSELECTION wParam:static_cast<uptr_t>(end) lParam:start];
        }
    }
    return static_cast<NSInteger>(bookmarkedLines.size());
}

- (BOOL)findMatchingBraceAtCaret:(sptr_t *)outBraceAtCaret opposite:(sptr_t *)outBraceOpposite {
    *outBraceAtCaret = -1;
    *outBraceOpposite = -1;
    const sptr_t docLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    if (docLen <= 0) {
        return NO;
    }
    const sptr_t caretPos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    sptr_t braceAtCaret = -1;
    BOOL isAfter = YES;

    if (caretPos > 0) {
        const sptr_t prevPos = [_sciView message:SCI_POSITIONBEFORE wParam:static_cast<uptr_t>(caretPos) lParam:0];
        if (prevPos == caretPos - 1) {
            const char chBefore = static_cast<char>([_sciView message:SCI_GETCHARAT
                                                               wParam:static_cast<uptr_t>(caretPos - 1)
                                                               lParam:0]);
            if (IsBraceChar(chBefore)) {
                braceAtCaret = caretPos - 1;
            }
        }
    }
    if (braceAtCaret < 0 && caretPos < docLen) {
        const sptr_t nextPos = [_sciView message:SCI_POSITIONAFTER wParam:static_cast<uptr_t>(caretPos) lParam:0];
        if (nextPos == caretPos + 1) {
            const char chAfter = static_cast<char>([_sciView message:SCI_GETCHARAT
                                                              wParam:static_cast<uptr_t>(caretPos)
                                                              lParam:0]);
            if (IsBraceChar(chAfter)) {
                braceAtCaret = caretPos;
                isAfter = NO;
            }
        }
    }
    if (braceAtCaret < 0) {
        return NO;
    }
    const sptr_t braceOpposite = [_sciView message:SCI_BRACEMATCH wParam:static_cast<uptr_t>(braceAtCaret) lParam:0];
    *outBraceAtCaret = braceAtCaret;
    *outBraceOpposite = braceOpposite;
    return (braceOpposite > braceAtCaret) ? isAfter : !isAfter;
}

- (void)updateBraceHighlight {
    if (self.isLargeFileMode) {
        return;
    }
    sptr_t braceAtCaret = -1;
    sptr_t braceOpposite = -1;
    [self findMatchingBraceAtCaret:&braceAtCaret opposite:&braceOpposite];
    if (braceAtCaret != -1 && braceOpposite == -1) {
        [_sciView message:SCI_BRACEBADLIGHT wParam:static_cast<uptr_t>(braceAtCaret) lParam:0];
        [_sciView message:SCI_SETHIGHLIGHTGUIDE wParam:0 lParam:0];
    } else {
        [_sciView message:SCI_BRACEHIGHLIGHT wParam:static_cast<uptr_t>(braceAtCaret) lParam:braceOpposite];
        if (braceAtCaret >= 0 && braceOpposite >= 0) {
            const sptr_t lineA = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(braceAtCaret) lParam:0];
            const sptr_t lineB = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(braceOpposite) lParam:0];
            if (lineA != lineB) {
                const sptr_t colA = [_sciView message:SCI_GETCOLUMN wParam:static_cast<uptr_t>(braceAtCaret) lParam:0];
                const sptr_t colB = [_sciView message:SCI_GETCOLUMN wParam:static_cast<uptr_t>(braceOpposite) lParam:0];
                [_sciView message:SCI_SETHIGHLIGHTGUIDE wParam:static_cast<uptr_t>(MIN(colA, colB)) lParam:0];
            } else {
                [_sciView message:SCI_SETHIGHLIGHTGUIDE wParam:0 lParam:0];
            }
        } else {
            [_sciView message:SCI_SETHIGHLIGHTGUIDE wParam:0 lParam:0];
        }
    }
}

- (BOOL)gotoMatchingBraceSelect:(BOOL)select {
    sptr_t braceAtCaret = -1;
    sptr_t braceOpposite = -1;
    const BOOL isInside = [self findMatchingBraceAtCaret:&braceAtCaret opposite:&braceOpposite];
    if (braceOpposite < 0) {
        return NO;
    }
    if (isInside) {
        if (braceOpposite > braceAtCaret) {
            braceAtCaret += 1;
        } else {
            braceOpposite += 1;
        }
    } else {
        if (braceOpposite > braceAtCaret) {
            braceOpposite += 1;
        } else {
            braceAtCaret += 1;
        }
    }
    const sptr_t targetLine = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(braceOpposite) lParam:0];
    [_sciView message:SCI_ENSUREVISIBLEENFORCEPOLICY wParam:static_cast<uptr_t>(targetLine) lParam:0];
    if (select) {
        [_sciView message:SCI_SETSEL wParam:static_cast<uptr_t>(braceAtCaret) lParam:braceOpposite];
    } else {
        [_sciView message:SCI_SETSEL wParam:static_cast<uptr_t>(braceOpposite) lParam:braceOpposite];
    }
    [_sciView message:SCI_SCROLLCARET wParam:0 lParam:0];
    return YES;
}

- (void)prepareSelectionAdd {
    int flags = 0;
    const BOOL empty = [_sciView message:SCI_GETSELECTIONEMPTY wParam:0 lParam:0] != 0;
    if (!empty) {
        const sptr_t start = [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
        const sptr_t end = [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0];
        if ([_sciView message:SCI_ISRANGEWORD wParam:static_cast<uptr_t>(start) lParam:end] != 0) {
            flags = SCFIND_WHOLEWORD;
        }
    }
    [_sciView message:SCI_TARGETWHOLEDOCUMENT wParam:0 lParam:0];
    [_sciView message:SCI_SETSEARCHFLAGS wParam:static_cast<uptr_t>(flags) lParam:0];
}

- (void)selectionAddNext {
    [self prepareSelectionAdd];
    [_sciView message:SCI_MULTIPLESELECTADDNEXT wParam:0 lParam:0];
}

- (void)selectionAddEach {
    [self prepareSelectionAdd];
    if ([_sciView message:SCI_GETSELECTIONEMPTY wParam:0 lParam:0] != 0) {
        [_sciView message:SCI_MULTIPLESELECTADDNEXT wParam:0 lParam:0];
    }
    [_sciView message:SCI_MULTIPLESELECTADDEACH wParam:0 lParam:0];
}

- (void)dropAdditionalSelections {
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    [_sciView message:SCI_SETEMPTYSELECTION wParam:static_cast<uptr_t>(pos) lParam:0];
}

#pragma mark - Editing, Comments, Indentation, EOL, Folding & Completion (#153)

- (void)maintainIndentationForChar:(int)ch {
    const sptr_t eolMode = [_sciView message:SCI_GETEOLMODE wParam:0 lParam:0];
    const BOOL isNewline = ((eolMode == SC_EOL_CRLF || eolMode == SC_EOL_LF) && ch == '\n') ||
                           (eolMode == SC_EOL_CR && ch == '\r');
    if (!isNewline) {
        return;
    }
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    const sptr_t curLine = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(pos) lParam:0];
    if (curLine <= 0) {
        return;
    }
    sptr_t prevLine = curLine - 1;
    while (prevLine > 0) {
        const sptr_t start = [_sciView message:SCI_POSITIONFROMLINE wParam:static_cast<uptr_t>(prevLine) lParam:0];
        const sptr_t end = [_sciView message:SCI_GETLINEENDPOSITION wParam:static_cast<uptr_t>(prevLine) lParam:0];
        if (end > start) {
            break;
        }
        prevLine -= 1;
    }
    sptr_t indent = [_sciView message:SCI_GETLINEINDENTATION wParam:static_cast<uptr_t>(prevLine) lParam:0];
    // Increase indent by one step if previous non-empty line ends with '{' or ':'.
    const sptr_t prevStart = [_sciView message:SCI_POSITIONFROMLINE wParam:static_cast<uptr_t>(prevLine) lParam:0];
    sptr_t prevEnd = [_sciView message:SCI_GETLINEENDPOSITION wParam:static_cast<uptr_t>(prevLine) lParam:0];
    while (prevEnd > prevStart) {
        const char last = static_cast<char>([_sciView message:SCI_GETCHARAT
                                                       wParam:static_cast<uptr_t>(prevEnd - 1)
                                                       lParam:0]);
        if (last == ' ' || last == '\t') {
            prevEnd -= 1;
            continue;
        }
        if (last == '{' || last == ':') {
            indent += self.indentWidth;
        }
        break;
    }
    if (indent > 0) {
        [_sciView message:SCI_SETLINEINDENTATION wParam:static_cast<uptr_t>(curLine) lParam:indent];
        const sptr_t indentPos = [_sciView message:SCI_GETLINEINDENTPOSITION
                                            wParam:static_cast<uptr_t>(curLine)
                                            lParam:0];
        [_sciView message:SCI_GOTOPOS wParam:static_cast<uptr_t>(indentPos) lParam:0];
    }
}

- (void)toggleBlockCommentWithPrefix:(NSString *)prefix {
    if (prefix.length == 0 || self.readOnly) {
        return;
    }
    const std::string comment(prefix.UTF8String);
    const std::string longComment = comment + " ";
    sptr_t selStart = [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
    sptr_t selEnd = [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0];
    const sptr_t caretPos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    const BOOL moveCaret = caretPos < selEnd;
    const sptr_t startLine = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(selStart) lParam:0];
    sptr_t endLine = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(selEnd) lParam:0];
    if (endLine > startLine && selEnd == [_sciView message:SCI_POSITIONFROMLINE wParam:static_cast<uptr_t>(endLine) lParam:0]) {
        endLine -= 1;
    }
    const sptr_t firstLineStart = [_sciView message:SCI_POSITIONFROMLINE wParam:static_cast<uptr_t>(startLine) lParam:0];

    [_sciView message:SCI_BEGINUNDOACTION wParam:0 lParam:0];
    for (sptr_t line = startLine; line <= endLine; ++line) {
        const sptr_t lineIndent = [_sciView message:SCI_GETLINEINDENTPOSITION wParam:static_cast<uptr_t>(line) lParam:0];
        const sptr_t lineEnd = [_sciView message:SCI_GETLINEENDPOSITION wParam:static_cast<uptr_t>(line) lParam:0];
        if (lineEnd <= lineIndent) {
            continue;
        }
        const sptr_t len = lineEnd - lineIndent;
        std::string buf(static_cast<size_t>(len), '\0');
        for (sptr_t k = 0; k < len; ++k) {
            buf[static_cast<size_t>(k)] = static_cast<char>([_sciView message:SCI_GETCHARAT
                                                                       wParam:static_cast<uptr_t>(lineIndent + k)
                                                                       lParam:0]);
        }
        if (buf.rfind(comment, 0) == 0) {
            const sptr_t removeLen = (buf.rfind(longComment, 0) == 0)
                ? static_cast<sptr_t>(longComment.size())
                : static_cast<sptr_t>(comment.size());
            [_sciView message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(lineIndent) lParam:0];
            [_sciView message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(lineIndent + removeLen) lParam:0];
            [_sciView message:SCI_REPLACETARGET wParam:0 lParam:reinterpret_cast<sptr_t>("")];
            if (line == startLine) selStart -= removeLen;
            selEnd -= removeLen;
        } else {
            const sptr_t addLen = static_cast<sptr_t>(longComment.size());
            [_sciView message:SCI_INSERTTEXT
                       wParam:static_cast<uptr_t>(lineIndent)
                       lParam:reinterpret_cast<sptr_t>(longComment.c_str())];
            if (line == startLine) selStart += addLen;
            selEnd += addLen;
        }
    }
    [_sciView message:SCI_ENDUNDOACTION wParam:0 lParam:0];

    if (selStart < firstLineStart) {
        if (selStart >= selEnd - static_cast<sptr_t>(longComment.size() - 1)) {
            selEnd = firstLineStart;
        }
        selStart = firstLineStart;
    }
    if (moveCaret) {
        [_sciView message:SCI_GOTOPOS wParam:static_cast<uptr_t>(selEnd) lParam:0];
        [_sciView message:SCI_SETCURRENTPOS wParam:static_cast<uptr_t>(selStart) lParam:0];
    } else {
        [_sciView message:SCI_SETSEL wParam:static_cast<uptr_t>(selStart) lParam:selEnd];
    }
}

- (void)toggleStreamCommentWithStart:(NSString *)startToken end:(NSString *)endToken {
    if (startToken.length == 0 || endToken.length == 0 || self.readOnly) {
        return;
    }
    const std::string rawStart(startToken.UTF8String);
    const std::string rawEnd(endToken.UTF8String);
    const std::string openTok = rawStart + " ";
    const std::string closeTok = " " + rawEnd;

    sptr_t selStart = [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
    sptr_t selEnd = [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0];
    if (selStart == selEnd) {
        selStart = [_sciView message:SCI_WORDSTARTPOSITION wParam:static_cast<uptr_t>(selStart) lParam:1];
        selEnd = [_sciView message:SCI_WORDENDPOSITION wParam:static_cast<uptr_t>(selEnd) lParam:1];
        if (selStart == selEnd) {
            return;
        }
    }

    const sptr_t len = selEnd - selStart;
    std::string selected(static_cast<size_t>(len), '\0');
    for (sptr_t k = 0; k < len; ++k) {
        selected[static_cast<size_t>(k)] = static_cast<char>([_sciView message:SCI_GETCHARAT
                                                                        wParam:static_cast<uptr_t>(selStart + k)
                                                                        lParam:0]);
    }

    [_sciView message:SCI_BEGINUNDOACTION wParam:0 lParam:0];
    if (selected.size() >= rawStart.size() + rawEnd.size() &&
        selected.rfind(rawStart, 0) == 0 &&
        selected.compare(selected.size() - rawEnd.size(), rawEnd.size(), rawEnd) == 0) {
        size_t trimStart = (selected.rfind(openTok, 0) == 0) ? openTok.size() : rawStart.size();
        size_t trimEnd = (selected.size() >= trimStart + closeTok.size() &&
                          selected.compare(selected.size() - closeTok.size(), closeTok.size(), closeTok) == 0)
            ? closeTok.size()
            : rawEnd.size();
        const std::string unwrapped = selected.substr(trimStart, selected.size() - trimStart - trimEnd);
        [_sciView message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(selStart) lParam:0];
        [_sciView message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(selEnd) lParam:0];
        [_sciView message:SCI_REPLACETARGET
                   wParam:static_cast<uptr_t>(unwrapped.size())
                   lParam:reinterpret_cast<sptr_t>(unwrapped.c_str())];
        [_sciView message:SCI_SETSEL wParam:static_cast<uptr_t>(selStart) lParam:(selStart + static_cast<sptr_t>(unwrapped.size()))];
    } else {
        [_sciView message:SCI_INSERTTEXT wParam:static_cast<uptr_t>(selStart) lParam:reinterpret_cast<sptr_t>(openTok.c_str())];
        selEnd += static_cast<sptr_t>(openTok.size());
        [_sciView message:SCI_INSERTTEXT wParam:static_cast<uptr_t>(selEnd) lParam:reinterpret_cast<sptr_t>(closeTok.c_str())];
        selEnd += static_cast<sptr_t>(closeTok.size());
        [_sciView message:SCI_SETSEL wParam:static_cast<uptr_t>(selStart) lParam:selEnd];
    }
    [_sciView message:SCI_ENDUNDOACTION wParam:0 lParam:0];
}

- (void)duplicateSelectionOrLine {
    [_sciView message:SCI_SELECTIONDUPLICATE wParam:0 lParam:0];
}

- (void)moveSelectedLinesUp {
    [_sciView message:SCI_MOVESELECTEDLINESUP wParam:0 lParam:0];
}

- (void)moveSelectedLinesDown {
    [_sciView message:SCI_MOVESELECTEDLINESDOWN wParam:0 lParam:0];
}

- (void)uppercaseSelection {
    [_sciView message:SCI_UPPERCASE wParam:0 lParam:0];
}

- (void)lowercaseSelection {
    [_sciView message:SCI_LOWERCASE wParam:0 lParam:0];
}

- (void)joinSelectedLines {
    [_sciView message:SCI_TARGETFROMSELECTION wParam:0 lParam:0];
    [_sciView message:SCI_LINESJOIN wParam:0 lParam:0];
}

- (void)splitSelectedLines {
    [_sciView message:SCI_TARGETFROMSELECTION wParam:0 lParam:0];
    [_sciView message:SCI_LINESSPLIT wParam:0 lParam:0];
}

- (void)reverseSelectedLines {
    [_sciView message:SCI_LINEREVERSE wParam:0 lParam:0];
}

- (void)convertEOLsToMode:(NSInteger)eolMode {
    [_sciView message:SCI_SETEOLMODE wParam:static_cast<uptr_t>(eolMode) lParam:0];
    [_sciView message:SCI_CONVERTEOLS wParam:static_cast<uptr_t>(eolMode) lParam:0];
}

- (void)convertIndentationToUseTabs:(BOOL)useTabs {
    if (self.readOnly) {
        return;
    }
    self.useTabs = useTabs;
    const NSInteger totalLines = self.lineCount;
    const sptr_t tabW = MAX(1, self.tabWidth);

    [_sciView message:SCI_BEGINUNDOACTION wParam:0 lParam:0];
    for (sptr_t line = 0; line < totalLines; ++line) {
        const sptr_t lineStart = [_sciView message:SCI_POSITIONFROMLINE wParam:static_cast<uptr_t>(line) lParam:0];
        const sptr_t indentPos = [_sciView message:SCI_GETLINEINDENTPOSITION wParam:static_cast<uptr_t>(line) lParam:0];
        if (indentPos <= lineStart) {
            continue;
        }
        const sptr_t cols = [_sciView message:SCI_GETLINEINDENTATION wParam:static_cast<uptr_t>(line) lParam:0];
        std::string replacement;
        if (useTabs) {
            replacement.append(static_cast<size_t>(cols / tabW), '\t');
            replacement.append(static_cast<size_t>(cols % tabW), ' ');
        } else {
            replacement.append(static_cast<size_t>(cols), ' ');
        }
        [_sciView message:SCI_SETTARGETSTART wParam:static_cast<uptr_t>(lineStart) lParam:0];
        [_sciView message:SCI_SETTARGETEND wParam:static_cast<uptr_t>(indentPos) lParam:0];
        [_sciView message:SCI_REPLACETARGET
                   wParam:static_cast<uptr_t>(replacement.size())
                   lParam:reinterpret_cast<sptr_t>(replacement.c_str())];
    }
    [_sciView message:SCI_ENDUNDOACTION wParam:0 lParam:0];
}

- (void)toggleCurrentFold {
    [_sciView message:SCI_COLOURISE wParam:0 lParam:-1];
    const sptr_t pos = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    sptr_t line = [_sciView message:SCI_LINEFROMPOSITION wParam:static_cast<uptr_t>(pos) lParam:0];
    const sptr_t level = [_sciView message:SCI_GETFOLDLEVEL wParam:static_cast<uptr_t>(line) lParam:0];
    if ((level & SC_FOLDLEVELHEADERFLAG) == 0) {
        const sptr_t parent = [_sciView message:SCI_GETFOLDPARENT wParam:static_cast<uptr_t>(line) lParam:0];
        if (parent >= 0) {
            line = parent;
        }
    }
    [_sciView message:SCI_TOGGLEFOLD wParam:static_cast<uptr_t>(line) lParam:0];
}

- (void)toggleAllFolds {
    [_sciView message:SCI_COLOURISE wParam:0 lParam:-1];
    const sptr_t maxLine = [_sciView message:SCI_GETLINECOUNT wParam:0 lParam:0];
    BOOL expanding = YES;
    for (sptr_t line = 0; line < maxLine; ++line) {
        const sptr_t level = [_sciView message:SCI_GETFOLDLEVEL wParam:static_cast<uptr_t>(line) lParam:0];
        if ((level & SC_FOLDLEVELHEADERFLAG) != 0) {
            expanding = [_sciView message:SCI_GETFOLDEXPANDED wParam:static_cast<uptr_t>(line) lParam:0] == 0;
            break;
        }
    }
    const int action = expanding ? SC_FOLDACTION_EXPAND : SC_FOLDACTION_CONTRACT;
    [_sciView message:SCI_FOLDALL wParam:static_cast<uptr_t>(action) lParam:0];
}

- (BOOL)isLineVisible:(NSInteger)oneBasedLine {
    if (oneBasedLine < 1) return NO;
    return [_sciView message:SCI_GETLINEVISIBLE wParam:static_cast<uptr_t>(oneBasedLine - 1) lParam:0] != 0;
}

- (NSArray<NSString *> *)wordCompletionsAtCaret {
    const sptr_t docLen = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    const char *rawPtr = reinterpret_cast<const char *>([_sciView message:SCI_GETCHARACTERPOINTER wParam:0 lParam:0]);
    if (!rawPtr || docLen <= 0) {
        return @[];
    }
    auto isWordChar = [](unsigned char c) -> bool {
        return std::isalnum(c) != 0 || c == '_';
    };
    const sptr_t caret = MIN(docLen, [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0]);
    sptr_t wordStart = caret;
    bool allDigits = true;
    while (wordStart > 0 && isWordChar(static_cast<unsigned char>(rawPtr[wordStart - 1]))) {
        wordStart -= 1;
        if (!std::isdigit(static_cast<unsigned char>(rawPtr[wordStart]))) {
            allDigits = false;
        }
    }
    const sptr_t rootLen = caret - wordStart;
    if (rootLen <= 0 || allDigits) {
        return @[];
    }
    std::string root(rawPtr + wordStart, static_cast<size_t>(rootLen));
    std::string lowerRoot = root;
    std::transform(lowerRoot.begin(), lowerRoot.end(), lowerRoot.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    struct CaseInsensitiveLess {
        bool operator()(const std::string &a, const std::string &b) const {
            const size_t n = std::min(a.size(), b.size());
            for (size_t i = 0; i < n; ++i) {
                const int ca = std::tolower(static_cast<unsigned char>(a[i]));
                const int cb = std::tolower(static_cast<unsigned char>(b[i]));
                if (ca != cb) return ca < cb;
            }
            if (a.size() != b.size()) return a.size() < b.size();
            return a < b;
        }
    };
    std::set<std::string, CaseInsensitiveLess> matches;

    sptr_t pos = 0;
    while (pos < docLen) {
        while (pos < docLen && !isWordChar(static_cast<unsigned char>(rawPtr[pos]))) {
            pos += 1;
        }
        const sptr_t start = pos;
        while (pos < docLen && isWordChar(static_cast<unsigned char>(rawPtr[pos]))) {
            pos += 1;
        }
        const sptr_t len = pos - start;
        if (start != wordStart && len > rootLen) {
            bool prefixMatch = true;
            for (sptr_t k = 0; k < rootLen; ++k) {
                if (std::tolower(static_cast<unsigned char>(rawPtr[start + k])) !=
                    static_cast<unsigned char>(lowerRoot[static_cast<size_t>(k)])) {
                    prefixMatch = false;
                    break;
                }
            }
            if (prefixMatch) {
                matches.emplace(rawPtr + start, static_cast<size_t>(len));
            }
        }
    }

    NSMutableArray<NSString *> *result = [NSMutableArray arrayWithCapacity:matches.size()];
    for (const std::string &w : matches) {
        NSString *ns = [[NSString alloc] initWithBytes:w.data() length:w.size() encoding:NSUTF8StringEncoding];
        if (ns) {
            [result addObject:ns];
        }
    }
    return result;
}

- (BOOL)showWordAutoCompletion {
    NSArray<NSString *> *words = [self wordCompletionsAtCaret];
    if (words.count == 0) {
        [_sciView message:SCI_AUTOCCANCEL wParam:0 lParam:0];
        return NO;
    }
    const sptr_t caret = [_sciView message:SCI_GETCURRENTPOS wParam:0 lParam:0];
    const sptr_t start = [_sciView message:SCI_WORDSTARTPOSITION wParam:static_cast<uptr_t>(caret) lParam:1];
    const sptr_t rootLen = MAX(0, caret - start);
    NSString *joined = [words componentsJoinedByString:@"\n"];
    [_sciView message:SCI_AUTOCSETIGNORECASE wParam:1 lParam:0];
    [_sciView message:SCI_AUTOCSETSEPARATOR wParam:'\n' lParam:0];
    [_sciView message:SCI_AUTOCSETMAXHEIGHT wParam:10 lParam:0];
    [_sciView message:SCI_AUTOCSHOW wParam:static_cast<uptr_t>(rootLen) lParam:reinterpret_cast<sptr_t>(joined.UTF8String)];
    return YES;
}

#pragma mark - Filter Lines (SCI_HIDELINES / SCI_SHOWLINES)

- (BlitterEditorFilterResult *)filterLinesMatching:(NSString *)pattern
                                         matchCase:(BOOL)matchCase
                                             regex:(BOOL)regex
                                            invert:(BOOL)invert {
    const NSInteger total = self.lineCount;
    [self showAllLines];

    BlitterEditorFilterResult *result = [BlitterEditorFilterResult new];
    result.totalLineCount = total;
    if (pattern.length == 0 || total <= 1) {
        result.visibleLineCount = total;
        return result;
    }

    const std::string pat(pattern.UTF8String);
    std::string lowerPat = pat;
    if (!matchCase && !regex) {
        std::transform(lowerPat.begin(), lowerPat.end(), lowerPat.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }

    std::regex compiledRegex;
    if (regex) {
        try {
            auto opts = std::regex_constants::ECMAScript;
            if (!matchCase) opts |= std::regex_constants::icase;
            compiledRegex = std::regex(pat, opts);
        } catch (const std::regex_error &) {
            result.visibleLineCount = total;
            return result;
        }
    }

    // Line 0 always stays visible in Scintilla (SCI_HIDELINES cannot hide line 0).
    NSInteger visibleCount = 1;
    NSInteger hideRunStart = -1;
    std::string lineBuf;

    for (NSInteger line = 1; line < total; ++line) {
        const sptr_t lineLen = [_sciView message:SCI_LINELENGTH wParam:static_cast<uptr_t>(line) lParam:0];
        lineBuf.resize(static_cast<size_t>(MAX(0, lineLen)) + 1);
        [_sciView message:SCI_GETLINE wParam:static_cast<uptr_t>(line) lParam:reinterpret_cast<sptr_t>(lineBuf.data())];
        lineBuf.resize(static_cast<size_t>(MAX(0, lineLen)));
        while (!lineBuf.empty() && (lineBuf.back() == '\r' || lineBuf.back() == '\n')) {
            lineBuf.pop_back();
        }

        bool matched = false;
        if (regex) {
            matched = std::regex_search(lineBuf, compiledRegex);
        } else if (matchCase) {
            matched = lineBuf.find(pat) != std::string::npos;
        } else {
            std::string lowerLine = lineBuf;
            std::transform(lowerLine.begin(), lowerLine.end(), lowerLine.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            matched = lowerLine.find(lowerPat) != std::string::npos;
        }
        if (invert) {
            matched = !matched;
        }

        if (matched) {
            visibleCount += 1;
            if (hideRunStart >= 0) {
                [_sciView message:SCI_HIDELINES wParam:static_cast<uptr_t>(hideRunStart) lParam:(line - 1)];
                hideRunStart = -1;
            }
        } else if (hideRunStart < 0) {
            hideRunStart = line;
        }
    }
    if (hideRunStart >= 0) {
        [_sciView message:SCI_HIDELINES wParam:static_cast<uptr_t>(hideRunStart) lParam:(total - 1)];
    }

    result.visibleLineCount = visibleCount;
    return result;
}

- (void)showAllLines {
    const NSInteger total = self.lineCount;
    if (total > 0) {
        [_sciView message:SCI_SHOWLINES wParam:0 lParam:(total - 1)];
    }
}

@end
