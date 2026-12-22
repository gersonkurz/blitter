#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

/// Text file encodings supported by the integrated editor (#151, matching Windows FileLoader).
typedef NS_ENUM(NSInteger, BlitterEditorEncoding) {
    BlitterEditorEncodingUTF8 = 0,
    BlitterEditorEncodingUTF8BOM = 1,
    BlitterEditorEncodingUTF16LE = 2,
    BlitterEditorEncodingUTF16BE = 3,
    BlitterEditorEncodingLatin1 = 4,
};

/// Result of an async file load via Scintilla's ILoader.
@interface BlitterEditorLoadResult : NSObject
@property (nonatomic, assign, nullable) void *documentPointer;
@property (nonatomic, assign) BOOL isLargeFile;
@property (nonatomic, assign) NSInteger eolMode; // 0 = CRLF, 1 = CR, 2 = LF
@property (nonatomic, assign) BlitterEditorEncoding encoding;
@property (nonatomic, assign) uint64_t byteCount;
@property (nonatomic, strong, nullable) NSDate *modificationDate;
@property (nonatomic, copy, nullable) NSString *errorMessage;
@end

/// Result of in-place Filter Lines (SCI_HIDELINES).
@interface BlitterEditorFilterResult : NSObject
@property (nonatomic, assign) NSInteger visibleLineCount;
@property (nonatomic, assign) NSInteger totalLineCount;
@end

/// Native Cocoa Scintilla + Lexilla editor view bridge for Swift.
@interface BlitterScintillaHost : NSView

@property (nonatomic, copy, nullable) void (^onModified)(BOOL isDirty);
@property (nonatomic, copy, nullable) void (^onUpdateUI)(NSInteger line, NSInteger column, NSInteger lineCount, NSInteger selectionLength);
@property (nonatomic, copy, nullable) void (^onFocus)(void);
@property (nonatomic, copy, nullable) void (^onFilesDropped)(NSArray<NSString *> *paths);
@property (nonatomic, copy, nullable) NSMenu * _Nullable (^contextMenuProvider)(void);

+ (NSString *)detectLexerForPath:(NSString *)filePath;
+ (NSString *)displayNameForLexer:(NSString *)lexerName;
+ (NSArray<NSString *> *)supportedLexers;

/// Document lifecycle (supports multi-document tabs with zero reload cost).
- (nullable void *)createDocumentLarge:(BOOL)isLarge;
- (void)setDocumentPointer:(void *)docPtr;
- (void)releaseDocumentPointer:(void *)docPtr;

/// Async file loading using Scintilla's ILoader on a background queue.
- (void)loadFileAtPath:(NSString *)path
   largeThresholdBytes:(uint64_t)thresholdBytes
            completion:(void (^)(BlitterEditorLoadResult *result))completion;

/// Writes the current document bytes in the specified encoding to disk and marks a save point.
- (nullable NSString *)saveDocumentToPath:(NSString *)path;
- (nullable NSString *)saveDocumentToPath:(NSString *)path encoding:(BlitterEditorEncoding)encoding;

/// Writes a copy of the current document without changing the save point (SciTE Save a Copy).
- (nullable NSString *)saveCopyToPath:(NSString *)path encoding:(BlitterEditorEncoding)encoding;

/// Text & navigation helpers.
@property (nonatomic, copy) NSString *text;
@property (nonatomic, readonly) BOOL isModified;
@property (nonatomic, readonly) NSInteger lineCount;
@property (nonatomic, readonly) NSInteger currentLine;   // 1-based
@property (nonatomic, readonly) NSInteger currentColumn; // 1-based
@property (nonatomic, readonly) NSInteger currentPosition;
@property (nonatomic, readonly) NSInteger selectionLength;
@property (nonatomic, readonly) NSInteger selectionCount;
@property (nonatomic, readonly) NSString *selectedText;
@property (nonatomic, readonly) NSString *wordAtCaret;
@property (nonatomic, readonly) NSString *tokenAtCaret;
@property (nonatomic, assign) NSInteger eolMode;         // 0 = CRLF, 1 = CR, 2 = LF
@property (nonatomic, assign) NSInteger tabWidth;
@property (nonatomic, assign) NSInteger indentWidth;
@property (nonatomic, assign) BOOL useTabs;
@property (nonatomic, assign) BOOL autoIndent;
@property (nonatomic, assign) BOOL readOnly;
@property (nonatomic, assign) BOOL wordWrap;
@property (nonatomic, assign) BOOL showWhitespace;
@property (nonatomic, assign) BOOL showEOL;
@property (nonatomic, assign) BOOL showLineNumbers;
@property (nonatomic, assign) BOOL showIndentationGuides;
@property (nonatomic, assign) BOOL showFoldMargin;
@property (nonatomic, assign) BOOL showLongLineGuide;
@property (nonatomic, assign) NSInteger longLineColumn;
@property (nonatomic, readonly) NSInteger zoomLevel;
@property (nonatomic, readonly) NSString *currentStyleFontName;

- (void)setSavePoint;
- (void)emptyUndoBuffer;
- (void)gotoLine:(NSInteger)oneBasedLine;
- (void)gotoLine:(NSInteger)oneBasedLine column:(NSInteger)oneBasedColumn;
- (void)focusEditor;
- (void)zoomInEditor;
- (void)zoomOutEditor;
- (void)resetZoomEditor;
- (void)undoEditor;
- (void)redoEditor;
- (void)cutEditor;
- (void)copyEditor;
- (void)pasteEditor;
- (void)selectAllEditor;

/// Syntax lexing & live Base16 theme sync.
- (void)applyLexerNamed:(NSString *)lexerName;
- (void)applyBase16Palette:(NSArray<NSNumber *> *)rgb16
                  fontName:(NSString *)fontName
                  fontSize:(NSInteger)fontSize
                 lexerName:(NSString *)lexerName
               isLargeFile:(BOOL)isLargeFile;

/// SciTE-style Find / Replace / Mark All.
- (BOOL)findNext:(NSString *)query
       matchCase:(BOOL)matchCase
       wholeWord:(BOOL)wholeWord
           regex:(BOOL)regex
       backslash:(BOOL)backslash
            wrap:(BOOL)wrap
     inSelection:(BOOL)inSelection
         reverse:(BOOL)reverse;

- (BOOL)replaceSelectionWith:(NSString *)replacement
                       regex:(BOOL)regex
                   backslash:(BOOL)backslash;

- (NSInteger)replaceAll:(NSString *)query
                   with:(NSString *)replacement
              matchCase:(BOOL)matchCase
              wholeWord:(BOOL)wholeWord
                  regex:(BOOL)regex
              backslash:(BOOL)backslash
            inSelection:(BOOL)inSelection;

- (NSInteger)markAll:(NSString *)query
           matchCase:(BOOL)matchCase
           wholeWord:(BOOL)wholeWord
               regex:(BOOL)regex
           backslash:(BOOL)backslash;

- (void)clearMarks;

/// Incremental search from a fixed anchor position (#152).
- (BOOL)incrementalFind:(NSString *)query
           fromPosition:(NSInteger)startPos
              matchCase:(BOOL)matchCase
                   wrap:(BOOL)wrap;

/// Bookmarks (margin 1, matching SciTEBase::Bookmark* #152).
- (void)toggleBookmark;
- (BOOL)hasBookmarkOnLine:(NSInteger)oneBasedLine;
- (BOOL)nextBookmarkSelect:(BOOL)select;
- (BOOL)previousBookmarkSelect:(BOOL)select;
- (void)clearAllBookmarks;
- (NSInteger)selectAllBookmarks;

/// Brace matching & multi-selection (matching SciTEBase::GoMatchingBrace & SelectionAdd #152).
- (BOOL)gotoMatchingBraceSelect:(BOOL)select;
- (void)selectionAddNext;
- (void)selectionAddEach;
- (void)dropAdditionalSelections;

/// SciTE Milestone 3 editing, comments, indentation, EOL, folding & word completion (#153).
- (void)toggleBlockCommentWithPrefix:(NSString *)prefix;
- (void)toggleStreamCommentWithStart:(NSString *)startToken end:(NSString *)endToken;
- (void)duplicateSelectionOrLine;
- (void)moveSelectedLinesUp;
- (void)moveSelectedLinesDown;
- (void)uppercaseSelection;
- (void)lowercaseSelection;
- (void)joinSelectedLines;
- (void)splitSelectedLines;
- (void)reverseSelectedLines;
- (void)convertEOLsToMode:(NSInteger)eolMode;
- (void)convertIndentationToUseTabs:(BOOL)useTabs;
- (void)toggleCurrentFold;
- (void)toggleAllFolds;
- (BOOL)isLineVisible:(NSInteger)oneBasedLine;
- (NSArray<NSString *> *)wordCompletionsAtCaret;
- (BOOL)showWordAutoCompletion;

/// In-place Filter Lines (keeps line 0 visible, hides non-matching lines via SCI_HIDELINES).
- (BlitterEditorFilterResult *)filterLinesMatching:(NSString *)pattern
                                         matchCase:(BOOL)matchCase
                                             regex:(BOOL)regex
                                            invert:(BOOL)invert;
- (void)showAllLines;

@end

NS_ASSUME_NONNULL_END
