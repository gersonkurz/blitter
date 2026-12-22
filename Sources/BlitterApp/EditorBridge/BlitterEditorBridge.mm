#import "BlitterEditorBridge.h"
#import "ScintillaView.h"
#import "Scintilla.h"
#import "ILexer.h"
#import "ILoader.h"
#import "Lexilla.h"
#import "SciLexer.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

@implementation BlitterEditorLoadResult
@end

@implementation BlitterEditorFilterResult
@end

namespace {

constexpr int kMarkIndicator = 8;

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
    [_sciView message:SCI_SETCODEPAGE wParam:SC_CP_UTF8 lParam:0];
    [_sciView message:SCI_SETTABWIDTH wParam:4 lParam:0];
    [_sciView message:SCI_SETUSETABS wParam:0 lParam:0];
    [_sciView message:SCI_SETINDENTATIONGUIDES wParam:SC_IV_LOOKBOTH lParam:0];
    [_sciView message:SCI_SETMARGINTYPEN wParam:0 lParam:SC_MARGIN_NUMBER];
    [_sciView message:SCI_SETMARGINWIDTHN wParam:0 lParam:48];
    [_sciView message:SCI_SETMARGINWIDTHN wParam:1 lParam:0];
    [_sciView message:SCI_SETMARGINWIDTHN wParam:2 lParam:14];
    [_sciView message:SCI_SETMARGINTYPEN wParam:2 lParam:SC_MARGIN_SYMBOL];
    [_sciView message:SCI_SETMARGINMASKN wParam:2 lParam:SC_MASK_FOLDERS];
    [_sciView message:SCI_SETMARGINSENSITIVEN wParam:2 lParam:1];
    [_sciView message:SCI_SETAUTOMATICFOLD wParam:(SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE) lParam:0];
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
            if (self.onUpdateUI) {
                self.onUpdateUI(self.currentLine, self.currentColumn, self.lineCount, self.selectionLength);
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
        bool firstChunk = true;
        int detectedEol = SC_EOL_LF;
        uint64_t totalRead = 0;
        bool failed = false;
        NSString *failureMessage = nil;

        while (in.good()) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            std::streamsize count = in.gcount();
            if (count <= 0) {
                break;
            }
            const char *ptr = buffer.data();
            size_t len = static_cast<size_t>(count);
            if (firstChunk) {
                firstChunk = false;
                if (len >= 3 && static_cast<unsigned char>(ptr[0]) == 0xEF &&
                    static_cast<unsigned char>(ptr[1]) == 0xBB &&
                    static_cast<unsigned char>(ptr[2]) == 0xBF) {
                    ptr += 3;
                    len -= 3;
                }
                detectedEol = DetectEolFromChunk(ptr, len);
            }
            if (len > 0) {
                const int status = loader->AddData(ptr, static_cast<Sci_Position>(len));
                if (status != SC_STATUS_OK) {
                    failed = true;
                    failureMessage = @"Out of memory while loading file into editor.";
                    break;
                }
                totalRead += len;
            }
        }

        if (!failed && in.bad()) {
            failed = true;
            failureMessage = @"I/O error while reading file from disk.";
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
            res.byteCount = totalRead;
            completion(res);
        });
    });
}

- (nullable NSString *)saveDocumentToPath:(NSString *)path {
    const sptr_t length = [_sciView message:SCI_GETLENGTH wParam:0 lParam:0];
    const char *rawPtr = reinterpret_cast<const char *>([_sciView message:SCI_GETCHARACTERPOINTER wParam:0 lParam:0]);
    NSData *data = (length > 0 && rawPtr != nullptr)
        ? [NSData dataWithBytesNoCopy:const_cast<char *>(rawPtr) length:static_cast<NSUInteger>(length) freeWhenDone:NO]
        : [NSData data];
    NSError *error = nil;
    if (![data writeToFile:path options:NSDataWritingAtomic error:&error]) {
        return error.localizedDescription ?: @"Could not save file.";
    }
    [_sciView message:SCI_SETSAVEPOINT wParam:0 lParam:0];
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

- (NSInteger)selectionLength {
    const sptr_t start = [_sciView message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
    const sptr_t end = [_sciView message:SCI_GETSELECTIONEND wParam:0 lParam:0];
    return static_cast<NSInteger>(MAX(0, end - start));
}

- (NSString *)selectedText {
    return [_sciView selectedString] ?: @"";
}

- (NSInteger)eolMode {
    return static_cast<NSInteger>([_sciView message:SCI_GETEOLMODE wParam:0 lParam:0]);
}

- (void)setEolMode:(NSInteger)eolMode {
    [_sciView message:SCI_SETEOLMODE wParam:static_cast<uptr_t>(eolMode) lParam:0];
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

- (void)setSavePoint {
    [_sciView message:SCI_SETSAVEPOINT wParam:0 lParam:0];
}

- (void)emptyUndoBuffer {
    [_sciView message:SCI_EMPTYUNDOBUFFER wParam:0 lParam:0];
}

- (void)gotoLine:(NSInteger)oneBasedLine {
    const NSInteger zeroBased = MAX(0, oneBasedLine - 1);
    [_sciView message:SCI_ENSUREVISIBLEENFORCEPOLICY wParam:static_cast<uptr_t>(zeroBased) lParam:0];
    [_sciView message:SCI_GOTOLINE wParam:static_cast<uptr_t>(zeroBased) lParam:0];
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
    [_sciView message:SCI_INDICSETFORE wParam:kMarkIndicator lParam:RgbToSci(base[0x0A])];

    if (isLargeFile) {
        [_sciView message:SCI_SETMARGINWIDTHN wParam:2 lParam:0];
        [_sciView message:SCI_SETWRAPMODE wParam:SC_WRAP_NONE lParam:0];
        [self applyLexerNamed:@"null"];
        [self updateLineNumberMarginWidth];
        return;
    }

    [_sciView message:SCI_SETMARGINWIDTHN wParam:2 lParam:14];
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
