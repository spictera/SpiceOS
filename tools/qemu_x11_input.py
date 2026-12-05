"""Inject real X11 input into a private QEMU GTK/SDL window via XTest."""
import ctypes as C
import time

class QemuX11Input:
    def __init__(self, width, height, pid, absolute_motion=False):
        self.x=C.CDLL('libX11.so.6');self.xt=C.CDLL('libXtst.so.6')
        ptr=C.c_void_p;window=C.c_ulong;integer=C.c_int;uint=C.c_uint
        self.x.XOpenDisplay.argtypes=[C.c_char_p];self.x.XOpenDisplay.restype=ptr
        self.x.XDefaultRootWindow.argtypes=[ptr];self.x.XDefaultRootWindow.restype=window
        self.x.XQueryTree.argtypes=[ptr,window,C.POINTER(window),C.POINTER(window),C.POINTER(C.POINTER(window)),C.POINTER(uint)]
        self.x.XFetchName.argtypes=[ptr,window,C.POINTER(ptr)]
        self.x.XInternAtom.argtypes=[ptr,C.c_char_p,integer];self.x.XInternAtom.restype=window
        self.x.XGetWindowProperty.argtypes=[ptr,window,window,C.c_long,C.c_long,integer,window,C.POINTER(window),C.POINTER(integer),C.POINTER(window),C.POINTER(window),C.POINTER(ptr)]
        self.x.XGetGeometry.argtypes=[ptr,window,C.POINTER(window),C.POINTER(integer),C.POINTER(integer),C.POINTER(uint),C.POINTER(uint),C.POINTER(uint),C.POINTER(uint)]
        self.x.XTranslateCoordinates.argtypes=[ptr,window,window,integer,integer,C.POINTER(integer),C.POINTER(integer),C.POINTER(window)]
        self.x.XFree.argtypes=[ptr];self.x.XRaiseWindow.argtypes=[ptr,window]
        self.x.XSetInputFocus.argtypes=[ptr,window,integer,window]
        self.x.XFlush.argtypes=[ptr];self.x.XCloseDisplay.argtypes=[ptr]
        self.x.XStringToKeysym.argtypes=[C.c_char_p];self.x.XStringToKeysym.restype=window
        self.x.XKeysymToKeycode.argtypes=[ptr,window];self.x.XKeysymToKeycode.restype=C.c_ubyte
        self.xt.XTestFakeMotionEvent.argtypes=[ptr,integer,integer,integer,window]
        self.xt.XTestFakeRelativeMotionEvent.argtypes=[ptr,integer,integer,window]
        self.xt.XTestFakeButtonEvent.argtypes=[ptr,uint,integer,window]
        self.xt.XTestFakeKeyEvent.argtypes=[ptr,uint,integer,window]
        self.display=self.x.XOpenDisplay(None)
        if not self.display:raise RuntimeError('Cannot open private X display; run under xvfb-run')
        self.root=self.x.XDefaultRootWindow(self.display);self.buttons=0
        self.pid=pid;self.pid_atom=self.x.XInternAtom(self.display,b'_NET_WM_PID',0)
        deadline=time.monotonic()+10
        candidate=None
        while time.monotonic()<deadline:
            candidate=self.find_window() or candidate
            if candidate and candidate[1:]==(width,height):break
            time.sleep(.05)
        else:
            self.close()
            if candidate:
                raise AssertionError(('QEMU frontend dimensions differ from guest',*candidate[1:],width,height))
            raise RuntimeError('QEMU X11 window not found')
        win=candidate[0]
        x=integer();y=integer();child=window()
        self.x.XTranslateCoordinates(self.display,win,self.root,0,0,C.byref(x),C.byref(y),C.byref(child))
        self.origin=(x.value,y.value);self.target=[width//2,height//2];self.absolute_motion=absolute_motion
        self.x.XRaiseWindow(self.display,win)
        self.x.XSetInputFocus(self.display,win,2,0)
        self.xt.XTestFakeMotionEvent(self.display,-1,x.value+width//2,y.value+height//2,0)
        self.x.XFlush(self.display);time.sleep(.2)
        if self.absolute_motion:
            return
        # GTK's first relative-mode click establishes the host pointer grab.
        # Do it at the guest's initial pointer position before test clicks.
        self.xt.XTestFakeButtonEvent(self.display,1,1,0)
        self.x.XFlush(self.display);time.sleep(.08)
        self.xt.XTestFakeButtonEvent(self.display,1,0,0)
        self.x.XFlush(self.display);time.sleep(.2)

    def window_pid(self, window):
        kind=C.c_ulong();fmt=C.c_int();count=C.c_ulong();remaining=C.c_ulong();value=C.c_void_p()
        status=self.x.XGetWindowProperty(self.display,window,self.pid_atom,0,1,0,0,C.byref(kind),C.byref(fmt),C.byref(count),C.byref(remaining),C.byref(value))
        try:
            if status==0 and fmt.value==32 and count.value==1 and value:
                return C.cast(value,C.POINTER(C.c_ulong))[0]
        finally:
            if value:self.x.XFree(value)
        return None

    def find_window(self):
        root=C.c_ulong();parent=C.c_ulong();children=C.POINTER(C.c_ulong)();count=C.c_uint()
        if not self.x.XQueryTree(self.display,self.root,C.byref(root),C.byref(parent),C.byref(children),C.byref(count)):return None
        result=None
        try:
            for i in range(count.value):
                win=children[i];name=C.c_void_p()
                if not self.x.XFetchName(self.display,win,C.byref(name)):continue
                try:title=C.string_at(name).decode(errors='replace')
                finally:self.x.XFree(name)
                if 'QEMU' not in title or self.window_pid(win)!=self.pid:continue
                x=C.c_int();y=C.c_int();w=C.c_uint();h=C.c_uint();border=C.c_uint();depth=C.c_uint()
                if self.x.XGetGeometry(self.display,win,C.byref(root),C.byref(x),C.byref(y),C.byref(w),C.byref(h),C.byref(border),C.byref(depth)):
                    if result is None or w.value*h.value>result[1]*result[2]:result=(win,w.value,h.value)
        finally:self.x.XFree(children)
        return result

    def command(self, text):
        words=text.split()
        if words[0]=='mouse_move':
            if len(words)!=3:raise ValueError('Frontend test supports X/Y motion only')
            if self.absolute_motion:
                self.target[0]+=int(words[1]);self.target[1]+=int(words[2])
                self.xt.XTestFakeMotionEvent(self.display,-1,self.origin[0]+self.target[0],self.origin[1]+self.target[1],0)
            else:self.xt.XTestFakeRelativeMotionEvent(self.display,int(words[1]),int(words[2]),0)
        elif words[0]=='mouse_button':
            buttons=int(words[1])
            for bit,button in [(1,1),(2,3),(4,2)]:
                if (buttons^self.buttons)&bit:self.xt.XTestFakeButtonEvent(self.display,button,bool(buttons&bit),0)
            self.buttons=buttons
        elif words[0]=='sendkey':
            names={'f12':'F12','ctrl':'Control_L','alt':'Alt_L','shift':'Shift_L','ret':'Return','spc':'space'}
            codes=[]
            for key in words[1].split('-'):
                code=self.x.XKeysymToKeycode(self.display,self.x.XStringToKeysym(names.get(key,key).encode()))
                if not code:raise ValueError('Unknown X11 key: '+key)
                codes.append(code)
            for code in codes:self.xt.XTestFakeKeyEvent(self.display,code,1,0)
            self.x.XFlush(self.display);time.sleep(int(words[2])/1000 if len(words)>2 else .1)
            for code in reversed(codes):self.xt.XTestFakeKeyEvent(self.display,code,0,0)
        else:return False
        self.x.XFlush(self.display)
        return True

    def close(self):
        if self.display:self.x.XCloseDisplay(self.display);self.display=None

    def cursor_image(self):
        """Read the actual X cursor sprite (ordinary screenshots omit it)."""
        class CursorImage(C.Structure):
            _fields_=[('x',C.c_short),('y',C.c_short),('width',C.c_ushort),('height',C.c_ushort),('xhot',C.c_ushort),('yhot',C.c_ushort),('serial',C.c_ulong),('pixels',C.POINTER(C.c_ulong)),('atom',C.c_ulong),('name',C.c_char_p)]
        fixes=C.CDLL('libXfixes.so.3');fixes.XFixesGetCursorImage.argtypes=[C.c_void_p];fixes.XFixesGetCursorImage.restype=C.POINTER(CursorImage)
        image=fixes.XFixesGetCursorImage(self.display)
        if not image:raise RuntimeError('Cannot read X cursor image')
        try:
            i=image.contents
            pixels=bytes(channel for n in range(i.width*i.height) for channel in ((i.pixels[n]>>16)&255,(i.pixels[n]>>8)&255,i.pixels[n]&255,(i.pixels[n]>>24)&255))
            return {'width':i.width,'height':i.height,'hotspot':[i.xhot,i.yhot],'pixels':pixels}
        finally:self.x.XFree(image)
