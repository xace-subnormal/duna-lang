" Resaltado de sintaxis de Duna.  Instalar: copiar editors/vim/* a ~/.vim/
if exists("b:current_syntax") | finish | endif

syn keyword dunaDecl      type arena data fn const extern process init use
syn keyword dunaKeyword   on read write update background load unload start stop let var unsafe with match try private as
syn keyword dunaCond      if else
syn keyword dunaOperator  and or not
syn keyword dunaBool      true false
syn keyword dunaType      int float bool string i32 u8 f32 i64 f64 soa
syn keyword dunaTrigger   changed each when tick after
syn match   dunaKeyword   "^test\ze \""
syn keyword dunaBuiltin   print exit len abs sqrt min max range zip map filter sum count fold error str
syn keyword dunaBuiltin   contains starts_with ends_with split join trim upper lower replace find keys values remove program_path
syn keyword dunaBuiltin   listen send broadcast ptr as_slice is_null
syn keyword dunaBuiltin   sin cos tan atan2 floor window capture_mouse fullscreen frame_size
syn keyword dunaBuiltin   read_file read_bytes write_file write_bytes append_file file_exists list_dir make_dir play_sound stop_sounds load_sound rumble listen_public connect disconnect
syn keyword dunaBuiltin   band bor bxor bnot shl shr ushr
syn keyword dunaBuiltin   bytes from_bytes code char
syn keyword dunaBuiltin   exp log log10 round ceil pow hypot sort sort_by sort_desc unique group_by min_by max_by sum_by
syn keyword dunaBuiltin   chars lines parse_int fixed bytes from_bytes code char
syn keyword dunaBuiltin   assert
syn keyword dunaBuiltin   chunks
syn keyword dunaSystem    Time Args Line InputEnd Key Message Connections
syn keyword dunaSystem    Screen Frame Keys Mouse Gpu Drawing Touches Now Env Pads Sounds Mixer Playing Passes Window KeyNames
syn match   dunaNumber    "\<\d[0-9_]*\(\.\d[0-9_]*\)\?\([eE][+-]\?\d\+\)\?\>"
syn match   dunaNumber    "\<0[xX][0-9a-fA-F_]\+\>"
syn match   dunaNumber    "\<0[bB][01_]\+\>"
syn match   dunaDuration  "\<\d\+\(ms\|s\)\>"
syn region  dunaInterp    contained matchgroup=dunaSpecial start="{" end="}" contains=TOP
syn match   dunaEscape    contained "\\[nte\"\\]\|{{\|}}"
syn region  dunaString    start=+"+ skip=+\\"+ end=+"+ contains=dunaEscape,dunaInterp
syn region  dunaRawString start=+`+ end=+`+
syn match   dunaComment   "//.*$" contains=@Spell
syn match   dunaOp        "|>\|=>\|!"

hi def link dunaDecl     Structure
hi def link dunaKeyword  Keyword
hi def link dunaCond     Conditional
hi def link dunaOperator Operator
hi def link dunaOp       Operator
hi def link dunaBool     Boolean
hi def link dunaType     Type
hi def link dunaTrigger  Function
hi def link dunaBuiltin  Function
hi def link dunaSystem   Constant
hi def link dunaNumber   Number
hi def link dunaDuration Number
hi def link dunaString   String
hi def link dunaRawString String
hi def link dunaEscape   SpecialChar
hi def link dunaSpecial  Special
hi def link dunaComment  Comment

let b:current_syntax = "duna"
