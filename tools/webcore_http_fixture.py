"""Loopback-only HTTP fixture for the WebCore ResourceHandle QEMU test."""

from contextlib import contextmanager
import gzip
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import random
import struct
import threading
import zlib


def checksum(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def png_chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


@contextmanager
def serve(request_log=None, before_tail=None, *, gzip_document=False, hold_script=None, hold_image=None, parallel=None, script_port=None, layout_profile=False):
    # Force growth of both encoded and decoded buffers. The PNG also
    # exercises the uncompressed binary path with embedded zero bytes.
    rng = random.Random(42)
    css = (b'body{background:#2468ac}'
           b'input{position:absolute;left:160px;top:20px;margin:0;width:120px;height:40px;'
           b'border:0;appearance:none;background:#555}'
           b'#edit{top:80px;background:#d04daa}#edit:not(:placeholder-shown){background:#95cd32}'
           b'#deep{top:1100px;background:#f3be26}#deep:checked{background:#14cedb}'
           b'.page-inline-TypeError-TypeError-cleaned-RangeError-ReferenceError-ready-object-function-string-number-symbol-re2-0-line-coerced-truthy-ordered-unary-keys-instance-switch-declared-calls input{background:#17b890}.page-inline-TypeError-TypeError-cleaned-RangeError-ReferenceError-ready-object-function-string-number-symbol-re2-0-line-coerced-truthy-ordered-unary-keys-instance-switch-declared-calls input.clicked-toggle-7:checked{background:#ef6a35}'
           b'.page-inline-TypeError-TypeError-cleaned-RangeError-ReferenceError-ready-object-function-string-number-symbol-re2-0-line-coerced-truthy-ordered-unary-keys-instance-switch-declared-calls input.clicked-toggle-8:not(:checked){background:#9256db}/*'
           + rng.randbytes(70000).hex().encode() + b'*/')
    encoded = gzip.compress(css, mtime=0)
    rows = b''.join(b'\0' + rng.randbytes(128 * 3) for _ in range(128))
    rows = rows[:1] + bytes.fromhex("da651b") + rows[4:]
    png = (b'\x89PNG\r\n\x1a\n' +
           png_chunk(b'IHDR', struct.pack('>IIBBBBB', 128, 128, 8, 2, 0, 0, 0)) +
           png_chunk(b'IDAT', zlib.compress(rows)) + png_chunk(b'IEND', b''))
    assert len(encoded) > 65536 and len(png) > 32768

    # Keep the controls beyond the inline session's 32 KiB limit.
    html = (b'<!doctype html><!--' + b'x' * 34000 +
            b'--><title>init</title><script>document.title="inline"</script>'
            b'<link rel="stylesheet" href="style.css">'
            b'<body id="controls" style="margin:0"><img src="image.png">'
            b'<input id="toggle" type="checkbox" aria-label="Toggle color">'
            b'<input id="edit" type="text" placeholder="Type">'
            b'<input id="deep" type="checkbox" aria-label="End of document">'
            b'<script src="toggle.js"></script><p>Preview text</p>')
    if before_tail:
        # Keep a script and the controls in the unsent tail. Exercise a
        # tokenizer boundary inside a long comment after Swedish text.
        html = html.replace(b'x' * 34000, b'').replace(
            b'<img src="image.png">', '<article><h2>Läs <em>mer</em></h2><!--'.encode() + b'x' * 34000
            + b'--><p>Second &amp; final paragraph.</p></article><img src="image.png">')
    # Require binary addition at load and a multi-part string with a number on click.
    # Mutating one instance must leave the other instance of the same literal intact.
    script = (b'var keys=function(){return ["title","className"];};'
              b'var pageKeys=keys();var inputKeys=keys();inputKeys[0]="id";'
              b'var counts=[6,7];var empty=[];'
              b'var args=["clicked-",...empty,...counts,...inputKeys];var removed=0;counts[removed]=0;'
              # The child's key must shadow the getter while prefix reads the child.
              b'var defaults={get key(){return "wrong";},get prefix(){return this["__proto__"];}};'
              b'var config=function(key,label){return Object.setPrototypeOf({prefix:"wrong",key:key,[label]:"page-"},defaults);};'
              b'var pageConfig=config(pageKeys[0],"__proto__");var clickConfig=config(pageKeys[0],"__proto__");'
              b'clickConfig.key=args[3];'
              # Array length is nonconfigurable. Strict deletion must reach the caller's catch.
              b'var strictRemove=function(array,key){"use strict";return delete array[key];};'
              b'var deletionName=function(array){if(delete array.length)return "wrong";'
              b'try{return strictRemove(array,"length");}catch(error){return error.name;}};'
              # Require independent catches for native call and computed write failures.
              # The exception must cross finally before its caller reads the original TypeError.
              b'var nativeFail=function(record){try{return Object.setPrototypeOf({},1);}'
              b'finally{record.suffix="-cleaned";}};'
              b'var nativeName=function(){var record={suffix:"-missing"};'
              b'try{return nativeFail(record);}catch(error){return error.name+record.suffix;}};'
              b'var writeName=function(array,key){try{array[key]=-1;return "wrong";}catch(error){return error.name;}};'
              # A local read before its let declaration must throw, then a fresh call must succeed.
              b'var readLocal=function(early){try{if(early)return local;let local="ready";return local;}'
              b'catch(error){return error.name;}};'
              # Exercise both optimized typeof comparisons and type strings from live cells.
              b'var types=function(obj,fn,text,num,token){'
              b'if(typeof obj!=="object"||typeof fn!=="function"||typeof text==="undefined")return "wrong";'
              # JSC optimizes these comparisons to is_cell_with_type.
              b'if(typeof text!=="string"||typeof num==="string"||typeof obj==="string")return "wrong";'
              b'if(typeof token!=="symbol"||typeof text==="symbol"||typeof token==="bigint")return "wrong";'
              b'return typeof obj+"-"+typeof fn+"-"+typeof text+"-"+typeof num+"-"+typeof token;};'
              # Repeated evaluation shares a compiled pattern, never the mutable lastIndex.
              b'var pattern=function(){return /in([a-z]+)/g;};'
              b'var regexState=function(){var first=pattern();first.lastIndex=2;var second=pattern();'
              b'var state="re"+first.lastIndex+"-"+second.lastIndex;'
              b'if(first===second)return "shared";'
              b'var match=first.exec("xxinline");'
              b'if(match===null||match.index!==2||first.lastIndex!==8)return "bad-index";'
              b'var captured=match[1]==="line";'
              b'if(!captured||match[0]!=="inline")return "bad-capture";'
              b'if(first.test("xxinline")||first.lastIndex!==0)return "bad-reset";'
              b'return state+"-"+match[1];};'
              # Abstract equality converts numeric strings. A failed object conversion must throw.
              b'var compare=function(text,num,obj){var same=text==num;'
              b'if(!same||num!=text||text===num||obj==null||text==null)return "wrong";'
              b'try{return obj==num;}catch(error){if(error.name==="TypeError")return "coerced";return "wrong";}};'
              # Check both conditional jumps and materialized logical negation on live cells.
              b'var truth=function(blank,title,doc,fn){var missing=!blank;var hidden=!doc;'
              b'if(blank||hidden||!missing)return "wrong";'
              b'if(title&&doc&&fn)return "truthy";return "wrong";};'
              # Check string ordering, numeric coercion, left-to-right order, NaN branches and TypeError.
              b'var ordered=function(){var order="";'
              b'var lhs={valueOf:function(){order+="L";return 2;}};'
              b'var rhs={valueOf:function(){order+="R";return 10;}};'
              b'if(!(lhs<rhs)||order!=="LR")return "wrong";'
              b'order="";'
              b'if(!(rhs>lhs)||order!=="RL")return "wrong";'
              b'if(!("alpha"<"beta")||!("beta">"alpha")||!("alpha"<="alpha")||!("beta">="beta"))return "wrong";'
              b'if(!("2"<10)||!("10">2)||!("10"<=10)||!("10">=10))return "wrong";'
              b'var nan={valueOf:function(){return NaN;}};'
              b'if(nan<1||nan>1||nan<=1||nan>=1)return "wrong";'
              b'var bad={valueOf:0,toString:0};'
              b'try{return bad<1;}catch(error){if(error.name==="TypeError")return "ordered";return "wrong";}};'
              # String operands force unary coercion. Failed updates must preserve the original object.
              b'var unary=function(text){var up=text;var down=text;'
              b'if(++up!==8||--down!==6||-text!==-7||~text!==-8)return "wrong";'
              b'var bad={valueOf:0,toString:0};var local=bad;'
              b'try{++local;}catch(error){if(error.name==="TypeError"&&local===bad)return "unary";}'
              b'return "wrong";};'
              # Each computed access must convert the key once, including accessor lookup.
              b'var keyChecks=function(){var calls=0;'
              b'var key={toString:function(){calls=calls+1;return "score";}};'
              b'var row={};row[key]=7;if(calls!==1||row[key]!==7||calls!==2)return "wrong";'
              b'if(!(key in row)||calls!==3||!delete row[key]||calls!==4||"score" in row)return "wrong";'
              b'var obj={[key]:9};if(calls!==5||obj.score!==9)return "wrong";'
              b'if(`a${key}b`!=="ascoreb"||calls!==6)return "wrong";'
              b'var bad={toString:function(){throw "key-error";}};'
              b'try{obj[bad]=1;}catch(error){if(error==="key-error"&&obj.score===9)return "keys";}'
              b'return "wrong";};'
              # Require ordinary prototype walks and nested Symbol.hasInstance calls.
              b'var instanceChecks=function(list){'
              b'if(!(list instanceof Array)||!(list instanceof Object)||7 instanceof Array)return "wrong";'
              b'var matcher={[Symbol.hasInstance]:function(item){'
              b'if(item===0)throw "instance-error";return item===list?"match":"";}};'
              b'if(!(list instanceof matcher)||7 instanceof matcher)return "wrong";'
              b'try{return 0 instanceof matcher;}catch(error){if(error!=="instance-error")return "wrong";}'
              b'try{return list instanceof 1;}catch(error){if(error.name==="TypeError")return "instance";}'
              b'return "wrong";};'
              # Three or more literal cases select JSC jump tables. Switch uses strict matching.
              b'var dense=function(n){switch(n){case -1:return 1;case 0:return 2;case 2:return 3;default:return 4;}};'
              b'var sparse=function(n){switch(n){case 3:return 1;case 5000:return 2;case 90000:return 3;default:return 4;}};'
              b'var letter=function(c){switch(c){case "a":return 1;case "b":case "c":return 2;default:return 3;}};'
              b'var word=function(s){switch(s){case "red":return 1;case "green":return 2;case "blue":return 3;default:return 4;}};'
              b'var switchChecks=function(part){'
              b'if(dense(-1)!==1||dense(-0)!==2||dense(2)!==3||dense(1)!==4||dense("2")!==4)return "wrong";'
              b'if(dense(0.5)!==4||dense(NaN)!==4||dense(2147483647)!==4)return "wrong";'
              b'if(sparse(5000)!==2||sparse(3)!==1||sparse(5001)!==4)return "wrong";'
              b'if(letter("b")!==2||letter("c")!==2||letter("ab")!==3||letter(97)!==3)return "wrong";'
              b'if(word(part+"een")!==2||word("gray")!==4||word(3)!==4)return "wrong";'
              b'return "switch";};'
              # Hoisted declarations must capture each invocation's own environment.
              b'var declarationChecks=function(){'
              b'var first=counter(2);var second=counter(9);'
              b'var expression=function(){return "declared";};'
              b'if(first===second||first()!==3||second()!==10||first()!==4)return "wrong";'
              b'return label(expression);'
              b'function counter(n){return increment;function increment(){n=n+1;return n;}}'
              b'function label(fn){return fn();}'
              b'};'
              # Catch non-callable targets in the invoking frame and across a caller boundary.
              b'var invoke=function(fn){return fn(7);};'
              b'var callChecks=function(){var record={};var attempts=0;'
              b'try{record.missing(attempts=attempts+1);return "wrong";}'
              b'catch(error){if(error.name!=="TypeError"||attempts!==1)return "wrong";}'
              b'try{invoke(record);return "wrong";}catch(error){if(!(error instanceof TypeError))return "wrong";}'
              b'try{invoke(42);return "wrong";}catch(error){if(error.name!=="TypeError")return "wrong";}'
              b'if(invoke(function(n){return n+1;})!==8)return "wrong";return "calls";};'
              b'var pageClass=function(page,options){'
              b'if(!(delete options.prefix))return "delete-failed";'
              b'if(!("prefix" in options))return "missing-getter";'
              b'return options.prefix+page[options.key]+"-"+deletionName(counts)+"-"+nativeName()+"-"+writeName(counts,"length")'
              b'+"-"+readLocal(true)+"-"+readLocal(false)+"-"+types(page,readLocal,page.title,removed,Symbol("probe"))+"-"+regexState()'
              b'+"-"+compare("07",7,{valueOf:0,toString:0})'
              b'+"-"+truth("",page.title,page,readLocal)'
              b'+"-"+ordered()+"-"+unary("7")+"-"+keyChecks()+"-"+instanceChecks(counts)+"-"+switchChecks("gr")+"-"+declarationChecks()+"-"+callChecks();};'
              b'var setClass=function(node,key,value){var classes=[];classes[0]=value;node[key]=classes[0];};'
              b'var titleArgs=[document,pageConfig];'
              b'setClass(document.getElementById("controls"),pageKeys[1],pageClass(...titleArgs));'
              # A setter on the grandparent must update the child's own numeric slot.
              b'var makeListener=function(prefix,count,key,styleKey){var slot=2;var field="current";'
              b'var counter={get [field](){return this[slot];},set [field](n){this[slot]=n;}};'
              b'var parent=Object.setPrototypeOf({},counter);'
              b'var state=Object.setPrototypeOf({prefix:prefix,[slot]:count},parent);'
              b'return function(){state[field]=state[field]+1;'
              b'this[styleKey]=state.prefix+this[key]+"-"+state[slot];};};'
              b'var targetButton=document.getElementById("toggle");'
              b'if((removed in counts) && delete counts[removed] && !(removed in counts))'
              b'targetButton.addEventListener("click",makeListener(args[0],...empty,args[1],...[clickConfig.key,args[4]]));')
    routes = {
        '/news/index.html': ('text/html; charset=utf-8',
            b'<!doctype html><base href="editions/"><article>'
            b'<a href="one?x=1&amp;y=2"><h2>First story</h2></a>'
            b'<h2><a href="two">Second <em>story</em></a></h2>'
            b'<p><a href="javascript:void(0)">No script</a></p>'
            b'<p>Mixed <a href="three">text</a></p></article>'
            b'<script src="/hold.js"></script><!--' + b'z' * 48000 + b'-->'),
        '/fullpreview': ('text/html; charset=utf-8',
            b'<!doctype html><body><div style="height:100px;background:#4169ad"></div><article>'
            + b''.join(f'<p>Story {i}</p>'.encode() for i in range(24))
            + b'</article><!--' + b'x' * 64000 + b'-->'),
        '/early': ('text/html; charset=utf-8',
            b'<!doctype html><style>#early{height:100px;background:#318c67}'
            b'.waiting::before,.waiting::after{content:"";display:block;height:50px;background:#a84336}'
            b'</style><body><div id="early" class="waiting"></div>'
            b'<script src="/early.js"></script>'
            # Resume past the scheduler's 4096-token checkpoint. The final
            # color requires both script execution and parsing the tail.
            + b'<!--buffered-->' * 4200
            + b'<script>if(window.earlyReady)document.getElementById("early").className="";'
            + b' ' * 1100 + b'</script></body>'),
        '/early.js': ('text/javascript', b'window.earlyReady=true;'),
        '/hold.js': ('text/javascript', b'document.title="done";'),
        '/news/editions/one?x=1&y=2': ('text/html', b'<!doctype html><h1>First story</h1>'),
        '/busy': ('text/html; charset=utf-8',
                  b'<!doctype html><article><h1>Script budget</h1><p>Before</p></article>'
                  + b'<script>var n = 0; while (n < 500000) { n = n + 1; }</script>' * 16
                  + b'<p>After</p>'),
        '/page/toggle.js': ('text/javascript; charset=utf-8', script),
        '/page/index.html': ('text/html; charset=utf-8', html),
        '/reader': ('text/html; charset=utf-8',
                    b'<!doctype html><script src="/unexpected.js"></script>'
                    + b''.join(f'<p><a href="/page/index.html">Länk {i} &amp; text</a></p>'.encode()
                               for i in range(80))),
        '/probe/style.css': ('text/css; charset=utf-8', encoded),
        '/probe/image.png': ('image/png', png),
    }
    routes['/parallel'] = ('text/html; charset=utf-8',
                           b'<!doctype html><head><link rel="stylesheet" href="/first.css">'
                           b'<link rel="stylesheet" href="/second.css">'
                           b'<link rel="stylesheet" href="/extra0.css">'
                           b'<link rel="stylesheet" href="/extra1.css">'
                           b'<link rel="stylesheet" href="/extra2.css">'
                           # Media qualifiers exclude these sheets from the head prefetcher.
                           b'<link rel="stylesheet" media="all" href="/demand1.css">'
                           b'<link rel="stylesheet" media="all" href="/demand2.css">'
                           b'<script defer src="/ready.js"></script>'
                           b'<script defer src="/finish.js"></script>'
                           # A blocking inline script must resume after the
                           # sheets arrive, before the body is constructed.
                           b'<script>window.sheetsReady=true;</script></head>'
                           b'<body id="outer"><main class="feed"><section><div class="feed">'
                           b'<aside><div id="box"></div></aside></div></section></main>'
                           b'<div style="width:240px;contain:layout paint;height:48px">'
                           b'<div style="width:50%;height:24px;background:#a655c1"></div>'
                           b'<div style="position:absolute;left:50%;top:24px;width:75%;height:24px;'
                           b'background:#278fad"></div></div></body>')
    if layout_profile:
        card = (b'<article><div><span>Local rendering test</span></div>'
                b'<div style="width:60%;height:12px"><b>nested</b></div></article>')
        rules = (b'<style>article{width:80%;margin:2px;position:relative}'
                 b'article:nth-child(3n){overflow:hidden}article:nth-child(5n){contain:layout paint}'
                 b'article:nth-child(7n){display:flow-root}</style>')
        mime, html = routes['/parallel']
        routes['/parallel'] = (mime, html.replace(b'</body>', rules + card * 160 + b'</body>'))
    routes['/first.css'] = ('text/css', gzip.compress(b'#box{height:80px;background:#d34458}', mtime=0))
    # The nearest .feed fails the child relation. Continue up to main,
    # and reject reversed ancestors even though both names are present.
    routes['/second.css'] = ('text/css', gzip.compress(
        b'#outer > .feed #box.ready{background:#318c67}'
        b'.feed #outer #box.ready,#outer > .feed > #box.ready{background:#d34458}', mtime=0))
    for i in range(3):
        routes[f'/extra{i}.css'] = ('text/css', gzip.compress(b'#box{border:0}', mtime=0))
    routes['/demand1.css'] = ('text/css', gzip.compress(b'#box{width:260px}', mtime=0))
    routes['/demand2.css'] = ('text/css', gzip.compress(b'#box{margin:0}', mtime=0))
    # Force the parser past the six inline variable sets, then verify
    # captures, default parameters and shadowing after the scope exits.
    routes['/ready.js'] = ('text/javascript',
        b'function outer(x){let y=(((((((x+1)))))));'
        b'return (z=2)=>{let x=(y+z);return ()=>x;};}'
        b'if(outer(39)()()===42)window.readyClass="ready";')
    routes['/finish.js'] = ('text/javascript', b'if(window.sheetsReady)document.getElementById("box").className=window.readyClass;')
    routes['/containers'] = ('text/html; charset=utf-8',
                             b'<!doctype html><style>body{margin:0}section{container-type:inline-size}'
                             b'div{height:60px;background:#9c4cba}'
                             b'@container (min-width:250px){div{background:#139374}}'
                             b'aside{width:200px;& > span{display:block;height:20px;'
                             b'background:#de7524}& > b{display:block;height:20px;'
                             b'background:#2168c3}}</style>'
                             b'<section style="width:180px"><div></div></section>'
                             b'<section style="width:340px"><div></div></section>'
                             b'<aside><span></span><b></b></aside>')
    routes['/feed'] = ('text/html; charset=utf-8',
                       b'<!doctype html><style>body{margin:0}article{height:320px}'
                       b'article div{height:160px;background:#18ad76}'
                       b'article:first-child div{background:#cb4f82}</style><body>' +
                       b'<article><div><h2>Feed item</h2></div></article>' * 12)
    # Solid 8x8 lossless samples. Check decoded pixels in the guest.
    routes['/pictures'] = ('text/html', b'<!doctype html><style>'
        b'@font-face{font-family:Remote;src:url(/unsupported.woff)}'
        b'body{font-family:Remote,sans-serif}</style><body>'
        b'<div style="width:240px;height:20px;background:#43a054"></div>'
        b'<img width="120" height="80" src="/pink.webp">'
        b'<img width="120" height="80" src="/blue.gif">'
        b'<img width="8" height="8" src="/small1.gif">'
        b'<img width="8" height="8" src="/small2.gif">'
        b'<img width="8" height="8" src="/small3.gif">'
        b'<img width="8" height="8" src="/small4.gif">'
        b'<img width="80" height="80" src="/amber.gif"><p>Font fallback</p>'
        b'<img decoding="async" loading="lazy" style="position:absolute;left:8px;top:500px;width:210px;height:400px" src="/below.gif">'
        b'<div style="position:absolute;top:0;left:440px;width:50px;height:3400px;background:#158461"></div>'
        b'<div style="position:absolute;top:1350px;left:8px;width:180px;height:2050px;background:#bd482a"></div>')
    routes['/pink.webp'] = ('image/webp', bytes.fromhex(
        '524946461e000000574542505650384c110000002f07c0010007509592d7b2ff8188e87f0000'))
    routes['/blue.gif'] = ('image/gif', bytes.fromhex(
        '47494638376108000800810000178dba0000000000000000002c000000000800080000080f0001081c48b0a0c18308132a4c1810003b'))
    routes['/below.gif'] = ('image/gif', routes['/blue.gif'][1].replace(
        bytes.fromhex('178dba'), bytes.fromhex('874abc')))
    # A seventh distinct image exceeds the six HTTP workers.
    for i in range(1, 5):
        routes[f'/small{i}.gif'] = routes['/blue.gif']
    routes['/amber.gif'] = ('image/gif', routes['/blue.gif'][1].replace(
        bytes.fromhex('178dba'), bytes.fromhex('edaa27'), 1))
    routes['/page/style.css'] = routes['/probe/style.css']
    routes['/page/image.png'] = routes['/probe/image.png']

    # A separate port gives the script a different origin. Deliberately
    # omit Access-Control-Allow-Origin so WebCore must reject its body.
    routes['/denied.js'] = ('text/javascript', b'window.deniedRan=true;')
    if script_port:
        routes['/reject'] = ('text/html; charset=utf-8',
            b'<!doctype html><body><div id="box" style="height:80px;background:red"></div>'
            # Exercise Cairo's antialiased path converter during paint.
            b'<div style="width:60px;height:40px;background:blue;transform:rotate(15deg)"></div>'
            + f'<script crossorigin="anonymous" src="http://10.0.2.2:{script_port}/denied.js"></script>'.encode()
            + b'<script>if(!window.deniedRan)document.getElementById("box").style.background="#318c67"</script>')

    class Handler(BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.1' if parallel else 'HTTP/1.0'

        def do_GET(self):
            if request_log is not None:
                request_log.append(self.path)
            if parallel and self.path in ('/demand1.css', '/demand2.css', '/first.css', '/second.css', '/extra0.css', '/extra1.css', '/extra2.css', '/ready.js', '/finish.js'):
                mime, payload = routes[self.path]
                decoded = gzip.decompress(payload) if mime.startswith('text/css') else payload
                parallel(self.path, self.client_address, len(decoded))
            if self.path == '/pink.webp' and hold_image:
                hold_image()
            if self.path in ('/hold.js', '/early.js') and hold_script:
                hold_script()
            if self.path in ('/start', '/newsstart'):
                self.send_response(302)
                self.send_header('Location', '/page/index.html' if self.path == '/start' else '/news/index.html')
                self.send_header('Content-Length', '0')
                self.end_headers()
                return
            if self.path not in routes:
                self.send_error(404)
                return
            mime, payload = routes[self.path]
            self.send_response(200)
            self.send_header('Content-Type', mime)
            split = 24576
            compressed = gzip_document and self.path == '/page/index.html'
            if compressed:
                encoder = zlib.compressobj(wbits=31)
                first = encoder.compress(payload[:split]) + encoder.flush(zlib.Z_SYNC_FLUSH)
                payload = first + encoder.compress(payload[split:]) + encoder.flush()
                split = len(first)
            if compressed or mime.startswith('text/css'):
                self.send_header('Content-Encoding', 'gzip')
            self.send_header('Content-Length', str(len(payload)))
            self.end_headers()
            if before_tail and self.path == '/page/index.html' and request_log.count(self.path) == 1:
                self.wfile.write(payload[:split])
                self.wfile.flush()
                before_tail()
                payload = payload[split:]
            self.wfile.write(payload)
            if parallel and self.path == '/parallel':
                # Simulate the peer expiring an idle connection without warning.
                self.close_connection = True

    with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield f'{server.server_port} {len(css)} {checksum(css)} {len(png)} {checksum(png)}\n'.encode()
        finally:
            server.shutdown()
            thread.join()
