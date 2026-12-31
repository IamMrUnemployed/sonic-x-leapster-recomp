# Our own Flash 5 start-up library. Written as Python syntax, compiled here to Flash 5 actions.
import ast,struct,zlib
SRC='''
def ASSetNative(o, major, names, first):
    i = 0
    while i < names.length:
        o[names[i]] = ASnative(major, i + first)
        i = i + 1
def Object(v):
    if not ASNew():
        return bare(ASnative(3, 3), v)
def Number(v):
    v = bare(ASnative(3, 1), v)
    if not ASNew():
        return v
    this.value = v
    ASSetPropFlags(this, None, 7)
def Boolean(v):
    v = bare(ASnative(3, 2), v)
    if not ASNew():
        return v
    this.value = v
    ASSetPropFlags(this, None, 7)
def String(v):
    if typeof(v) == "undefined":
        v = ""
    else:
        v = bare(ASnative(3, 0), v)
    if not ASNew():
        return v
    this.length = mblen(v)
    this.value = v
    ASSetPropFlags(this, None, 7)
def Array():
    ASSetPropFlags(this, None, 0)
    n = arguments.length
    if n == 1:
        if typeof(arguments[0]) == "number":
            this.length = arguments[0]
            return
    i = 0
    while i < n:
        this[i] = arguments[i]
        i = i + 1
    this.length = n
def Sound(target):
    this.target = target
    ASSetPropFlags(this, None, 7)
def Color(target):
    this.target = target
    ASSetPropFlags(this, None, 7)
def MovieClip():
    pass
ASSetPropFlags = ASnative(1, 0)
ASNew = ASnative(2, 0)
escape = ASnative(100, 0)
unescape = ASnative(100, 1)
parseInt = ASnative(100, 2)
parseFloat = ASnative(100, 3)
trace = ASnative(100, 4)
updateAfterEvent = ASnative(9, 0)
isNaN = ASnative(200, 18)
isFinite = ASnative(200, 19)
o = Object.prototype
def o_valueOf():
    return this
def o_toString():
    return "[object Object]"
ASSetPropFlags(o, None, 3)
o = Number.prototype
def o_valueOf():
    return this.value
o.toString = ASnative(3, 4)
ASSetPropFlags(o, None, 3)
Number.NaN = NaN
Number.POSITIVE_INFINITY = Infinity
Number.NEGATIVE_INFINITY = 0 - Infinity
Number.MIN_VALUE = 5e-324
Number.MAX_VALUE = 1.7976931348623157e+308
ASSetPropFlags(Number, None, 7)
o = Boolean.prototype
def o_valueOf():
    return this.value
def o_toString():
    return tostr(this.value)
ASSetPropFlags(o, None, 3)
o = String.prototype
def o_valueOf():
    return this.value
def o_toString():
    return this.value
ASSetNative(o, 102, ["toUpperCase", "toLowerCase"], 0)
ASSetPropFlags(o, None, 3)
o = Array.prototype
def o_push():
    i = 0
    while i < arguments.length:
        this[this.length] = arguments[i]
        i = i + 1
    return this.length
def o_pop():
    if this.length < 1:
        return
    v = this[this.length - 1]
    this.length = this.length - 1
    return v
def o_shift():
    if this.length < 1:
        return
    v = this[0]
    i = 1
    while i < this.length:
        this[i - 1] = this[i]
        i = i + 1
    this.length = this.length - 1
    return v
def o_unshift():
    n = arguments.length
    i = this.length - 1
    while not i < 0:
        this[i + n] = this[i]
        i = i - 1
    i = 0
    while i < n:
        this[i] = arguments[i]
        i = i + 1
    return this.length
def o_join(sep):
    if typeof(sep) == "undefined":
        sep = ","
    s = ""
    i = 0
    while i < this.length:
        if 0 < i:
            s = s + sep
        s = s + tostr(this[i])
        i = i + 1
    return s
def o_toString():
    return this.join(",")
def o_reverse():
    i = 0
    j = this.length - 1
    while i < j:
        t = this[i]
        this[i] = this[j]
        this[j] = t
        i = i + 1
        j = j - 1
    return this
ASSetPropFlags(o, None, 3)
Math = {"E": 2.718281828459045, "LN10": 2.302585092994046, "LN2": 0.6931471805599453, "PI": 3.141592653589793, "SQRT2": 1.4142135623730951, "SQRT1_2": 0.7071067811865476}
ASSetNative(Math, 200, ["abs", "min", "max", "sin", "cos", "atan2", "tan", "exp", "log", "sqrt", "round", "random", "floor", "ceil", "atan", "asin", "acos", "pow"], 0)
ASSetPropFlags(Math, None, 7)
o = Sound.prototype
ASSetNative(o, 500, ["getPan", "getTransform", "getVolume", "setPan", "setTransform", "setVolume", "stop", "attachSound", "start"], 0)
ASSetPropFlags(o, None, 7)
o = MovieClip.prototype
def o_play():
    target("play", this._target)
def o_stop():
    target("stop", this._target)
def o_nextFrame():
    target("next", this._target)
def o_prevFrame():
    target("prev", this._target)
def o_gotoAndPlay(frame):
    target("gotoplay", this._target, frame)
def o_gotoAndStop(frame):
    target("gotostop", this._target, frame)
def o_removeMovieClip():
    target("remove", this._target)
def o_unloadMovie():
    target("unload", this._target)
def o_loadMovie(url):
    target("load", this._target, url)
ASSetNative(o, 900, ["attachMovie", "swapDepths", "localToGlobal", "globalToLocal", "hitTest", "getBounds", "getBytesTotal", "getBytesLoaded"], 0)
ASSetPropFlags(o, None, 3)
o = Color.prototype
ASSetNative(o, 700, ["setRGB", "setTransform", "getRGB", "getTransform"], 0)
ASSetPropFlags(o, None, 7)
Selection = {}
ASSetNative(Selection, 600, ["getBeginIndex", "getEndIndex", "getCaretIndex", "getFocus", "setFocus", "setSelection"], 0)
ASSetPropFlags(Selection, None, 7)
Mouse = {"show": ASnative(5, 0), "hide": ASnative(5, 1)}
ASSetPropFlags(Mouse, None, 7)
Key = {"BACKSPACE": 8, "TAB": 9, "ENTER": 13, "SHIFT": 16, "CONTROL": 17, "CAPSLOCK": 20, "ESCAPE": 27, "SPACE": 32, "PGUP": 33, "PGDN": 34, "END": 35, "HOME": 36, "LEFT": 37, "UP": 38, "RIGHT": 39, "DOWN": 40, "INSERT": 45, "DELETEKEY": 46}
ASSetNative(Key, 800, ["getAscii", "getCode", "isDown", "isToggled"], 0)
ASSetPropFlags(Key, None, 7)
'''
z=lambda s:s.encode()+b'\0'
def rec(op,p): return bytes([op])+struct.pack('<H',len(p))+p
def push(v):
    if v is None: p=b'\2'
    elif v is Ellipsis: p=b'\3'
    elif isinstance(v,bool): p=b'\5'+bytes([v])
    elif isinstance(v,str): p=b'\0'+z(v)
    elif isinstance(v,int): p=b'\7'+struct.pack('<i',v)
    else: d=struct.pack('<d',v); p=b'\6'+d[4:]+d[:4]
    return rec(0x96,p)
GET=b'\x1c'; SET=b'\x1d'; POP=b'\x17'
def ex(n):
    if isinstance(n,ast.Constant): return push(n.value)
    if isinstance(n,ast.Name): return push(n.id)+GET
    if isinstance(n,ast.Attribute): return ex(n.value)+push(n.attr)+b'\x4e'
    if isinstance(n,ast.Subscript): return ex(n.value)+ex(n.slice)+b'\x4e'
    if isinstance(n,ast.List): return b''.join(ex(e) for e in reversed(n.elts))+push(len(n.elts))+b'\x42'
    if isinstance(n,ast.Dict): return b''.join(ex(k)+ex(v) for k,v in zip(n.keys,n.values))+push(len(n.keys))+b'\x43'
    if isinstance(n,ast.BinOp): return ex(n.left)+ex(n.right)+{ast.Add:b'\x47',ast.Sub:b'\x0b'}[type(n.op)]
    if isinstance(n,ast.UnaryOp): return ex(n.operand)+b'\x12'
    if isinstance(n,ast.Compare): return ex(n.left)+ex(n.comparators[0])+{ast.Lt:b'\x48',ast.Eq:b'\x49'}[type(n.ops[0])]
    if isinstance(n,ast.Call):
        f=n.func; a=n.args; args=lambda a:b''.join(ex(x) for x in reversed(a))+push(len(a))
        if isinstance(f,ast.Name) and f.id in('typeof','tostr','mblen'): return ex(a[0])+{'typeof':b'\x44','tostr':b'\x4b','mblen':b'\x31'}[f.id]
        if isinstance(f,ast.Name) and f.id=='bare': return args(a[1:])+ex(a[0])+push(...)+b'\x52'
        if isinstance(f,ast.Attribute): return args(a)+ex(f.value)+push(f.attr)+b'\x52'
        return args(a)+push(f.id)+b'\x3d'
    raise SyntaxError(ast.dump(n))
def target(a):
    k=a[0].value; t=ex(a[1])
    if k=='remove': return t+b'\x25'
    if k=='unload': return push('')+t+rec(0x9a,b'\x40')
    if k=='load': return ex(a[2])+t+rec(0x9a,b'\x40')
    m={'play':b'\6','stop':b'\7','next':b'\4','prev':b'\5'}.get(k) or ex(a[2])+rec(0x9f,b'\1' if k=='gotoplay' else b'\0')
    return t+b'\x20'+m+rec(0x8b,z(''))
def fn(name,n):
    body=block(n.body,{a.arg for a in n.args.args})
    return rec(0x9b,z(name)+struct.pack('<H',len(n.args.args))+b''.join(z(a.arg) for a in n.args.args)+struct.pack('<H',len(body)))+body
def block(ss,loc):
    r=b''
    for s in ss:
        if isinstance(s,ast.FunctionDef):
            r+= push('o')+GET+push(s.name[2:])+fn('',s)+b'\x4f' if s.name.startswith('o_') else fn(s.name,s)
        elif isinstance(s,ast.Assign):
            t=s.targets[0]
            if isinstance(t,ast.Name):
                new=loc is not None and t.id not in loc
                r+=push(t.id)+ex(s.value)+(b'\x3c' if new else SET)
                if new: loc.add(t.id)
            else: r+=ex(t.value)+(push(t.attr) if isinstance(t,ast.Attribute) else ex(t.slice))+ex(s.value)+b'\x4f'
        elif isinstance(s,ast.Return): r+=(ex(s.value) if s.value else push(...))+b'\x3e'
        elif isinstance(s,ast.If):
            a=block(s.body,loc); e=block(s.orelse,loc)
            if e: a+=rec(0x99,struct.pack('<h',len(e)))
            r+=ex(s.test)+b'\x12'+rec(0x9d,struct.pack('<h',len(a)))+a+e
        elif isinstance(s,ast.While):
            a=block(s.body,loc); c=ex(s.test)+b'\x12'
            r+=c+rec(0x9d,struct.pack('<h',len(a)+5))+a+rec(0x99,struct.pack('<h',-(len(c)+5+len(a)+5)))
        elif isinstance(s,ast.Expr):
            r+=target(s.value.args) if s.value.func.__class__ is ast.Name and s.value.func.id=='target' else ex(s.value)+POP
        elif not isinstance(s,ast.Pass): raise SyntaxError(ast.dump(s))
    return r
def swf():
    act=block(ast.parse(SRC).body,None)+b'\0'
    tag=lambda t,d:struct.pack('<HI',t<<6|63,len(d))+d
    body=bytes([0])+struct.pack('<HH',12<<8,1)+tag(9,b'\xff\xff\xff')+tag(12,act)+struct.pack('<HH',1<<6,0)
    return b'FWS\5'+struct.pack('<I',8+len(body))+body
