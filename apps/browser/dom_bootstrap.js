/* Small Web API layer over guest LibDOM; unsupported APIs remain absent. */
(()=>{
 const p=globalThis.__nodePrototype; delete globalThis.__nodePrototype;
 const pageURL=globalThis.__pageURL,baseURL=globalThis.__baseURL,resolveURL=globalThis.__resolveURL;
 const queueData=globalThis.__queueData;
 delete globalThis.__pageURL;delete globalThis.__baseURL;delete globalThis.__resolveURL;
 delete globalThis.__queueData;
 function urlParts(href){
  const [,scheme,authority='',path='',search='',hash='']=href.match(/^([^:]+:)(?:\/\/([^/?#]*))?([^?#]*)(\?[^#]*)?(#.*)?$/);
  const protocol=scheme.toLowerCase();
  const host=authority.toLowerCase(),delimiter=host.lastIndexOf(':');
  const hostname=delimiter<0?host:host.slice(0,delimiter);
  const rawPort=delimiter<0?'':host.slice(delimiter+1);
  const port=protocol==='https:'&&+rawPort===443||protocol==='http:'&&+rawPort===80?'':rawPort;
  const canonicalHost=hostname+(port?':'+port:'');
  const network=protocol==='http:'||protocol==='https:';
  const pathname=path||(network?'/':'');
  const origin=network?protocol+'//'+canonicalHost:'null';
  return {href:network?origin+pathname+search+hash:href,protocol,origin,host:canonicalHost,hostname,port,pathname,search,hash};
 }
 class URL {
  constructor(input,base){
   const reference=String(input),resolved=resolveURL(reference,base===undefined?undefined:String(base));
   if(resolved===null)throw new TypeError('Invalid URL');
   Object.assign(this,urlParts(resolved));
  }
  toString(){return this.href;}
  toJSON(){return this.href;}
 }
 globalThis.URL=URL;
 class URLSearchParams {
  #items;
  constructor(query=''){
   const decode=text=>{try{return decodeURIComponent(text.replace(/\+/g,' '));}catch{return text.replace(/\+/g,' ');}};
   this.#items=String(query).replace(/^\?/,'').split('&').filter(Boolean).map(part=>{
    const index=part.indexOf('=');
    return index<0?[decode(part),'']:[decode(part.slice(0,index)),decode(part.slice(index+1))];
   });
  }
  get(name){name=String(name);return this.#items.find(([key])=>key===name)?.[1]??null;}
  getAll(name){name=String(name);return this.#items.filter(([key])=>key===name).map(([,value])=>value);}
  has(name){return this.get(name)!==null;}
  delete(name,value){
   name=String(name);if(value!==undefined)value=String(value);
   this.#items=this.#items.filter(([key,item])=>key!==name||value!==undefined&&item!==value);
  }
  append(name,value){this.#items.push([String(name),String(value)]);}
  toString(){
   const encode=text=>encodeURIComponent(text).replace(/[!'()~]/g,c=>'%'+c.charCodeAt(0).toString(16).toUpperCase()).replace(/%20/g,'+');
   return this.#items.map(([key,value])=>encode(key)+'='+encode(value)).join('&');
  }
 }
 globalThis.URLSearchParams=URLSearchParams;
 class Headers {
  #fields=new Map();
  constructor(init){
   if(init===undefined)return;
   if(init===null)throw new TypeError('Invalid headers');
   for(const entry of typeof init[Symbol.iterator]==='function'?init:Object.entries(init)){
    const fields=Array.from(entry);
    if(fields.length!==2)throw new TypeError('A header needs a name and a value');
    this.append(fields[0],fields[1]);
   }
  }
  static #name(name){
   name=String(name);
   if(!/^[!#$%&'*+.^_\x60|~0-9a-zA-Z-]+$/.test(name))throw new TypeError('Invalid header name');
   return name.toLowerCase();
  }
  static #value(value){
   value=String(value).replace(/^[\t\r\n ]+|[\t\r\n ]+$/g,'');
   if(/[\u0000\r\n]/.test(value)||/[^\u0000-\u00ff]/.test(value))throw new TypeError('Invalid header value');
   return value;
  }
  append(name,value){
   name=Headers.#name(name);value=Headers.#value(value);
   this.#fields.set(name,this.#fields.has(name)?this.#fields.get(name)+', '+value:value);
  }
  set(name,value){this.#fields.set(Headers.#name(name),Headers.#value(value));}
  get(name){return this.#fields.get(Headers.#name(name))??null;}
  has(name){return this.#fields.has(Headers.#name(name));}
  delete(name){this.#fields.delete(Headers.#name(name));}
  *entries(){for(const name of [...this.#fields.keys()].sort())yield [name,this.#fields.get(name)];}
  *keys(){for(const [name] of this.entries())yield name;}
  *values(){for(const [,value] of this.entries())yield value;}
  [Symbol.iterator](){return this.entries();}
  forEach(callback,receiver){for(const [name,value] of this)callback.call(receiver,value,name,this);}
 }
 globalThis.Headers=Headers;
 let activeURL=urlParts(pageURL);
 const location={toString(){return this.href;}};
 for(const key of Object.keys(activeURL))Object.defineProperty(location,key,{get:()=>activeURL[key],enumerable:true});
 Object.freeze(location);
 Object.defineProperty(globalThis,'location',{value:location});
 Object.defineProperties(document,{
  location:{value:location},URL:{get:()=>location.href},
  baseURI:{get:()=>baseURL===pageURL?location.href:baseURL},referrer:{value:''}
 });
 const historyEntries=[{url:activeURL,state:null}];
 let historyIndex=0;
 function updateHistory(state,reference,replace){
  let url=activeURL;
  if(reference!==undefined&&reference!==null&&String(reference)!==''){
   url=new URL(reference,activeURL.href);
   if(location.origin==='null'||url.origin!==location.origin)throw new TypeError('History URL must share the document origin');
  }
  const saved=state==null?null:JSON.parse(JSON.stringify(state));
  if(!replace){
   historyEntries.splice(historyIndex+1);
   if(historyEntries.length===32){historyEntries.shift();historyIndex--;}
   historyIndex++;
  }
  historyEntries[historyIndex]={url,state:saved};activeURL=url;
 }
 const history={
  get state(){return historyEntries[historyIndex].state;},
  get length(){return historyEntries.length;},
  pushState(state,title,url){updateHistory(state,url,false);},
  replaceState(state,title,url){updateHistory(state,url,true);},
  go(offset=0){
   offset=Math.trunc(Number(offset));
   if(!offset||!Number.isFinite(offset))return;
   setTimeout(()=>{
    const index=historyIndex+offset;
    if(index<0||index>=historyEntries.length)return;
    historyIndex=index;activeURL=historyEntries[index].url;
    const event=new Event('popstate');event.state=history.state;
    globalThis.dispatchEvent(event);
   },0);
  },
  back(){this.go(-1);},forward(){this.go(1);}
 };
 Object.defineProperty(globalThis,'history',{value:history});
 globalThis.top=globalThis.parent=globalThis;
 class Storage {
  #items=new Map();
  #size=0;
  get length(){return this.#items.size;}
  key(index){return [...this.#items.keys()][index>>>0]??null;}
  getItem(key){return this.#items.get(String(key))??null;}
  setItem(key,value){
   key=String(key);value=String(value);
   const old=this.#items.get(key);
   const size=this.#size+value.length+(old===undefined?key.length: -old.length);
   if(size>262144||old===undefined&&this.#items.size>=1024)throw new RangeError('Storage quota exceeded');
   this.#items.set(key,value);this.#size=size;
  }
  removeItem(key){
   key=String(key);const value=this.#items.get(key);
   if(this.#items.delete(key))this.#size-=key.length+value.length;
  }
  clear(){this.#items.clear();this.#size=0;}
 }
 globalThis.Storage=Storage;
 Object.defineProperties(globalThis,{localStorage:{value:new Storage()},sessionStorage:{value:new Storage()}});
 class Event {
  constructor(type,options={}) {this.type=String(type);this.bubbles=!!options.bubbles;this.cancelable=!!options.cancelable;this.defaultPrevented=false;this.target=null;this.currentTarget=null;this._stop=false;}
  preventDefault(){if(this.cancelable)this.defaultPrevented=true;}
  stopPropagation(){this._stop=true;}
 }
 function addEventListener(type,fn,options){if(typeof fn!=='function'&&typeof fn?.handleEvent!=='function')return;if(!Object.hasOwn(this,'_listeners'))this._listeners=Object.create(null);let list=this._listeners[type]??=[];if(!list.some(e=>e.fn===fn))list.push({fn,once:!!options?.once});}
 function removeEventListener(type,fn){if((Object.hasOwn(this,'_listeners')?this._listeners[type]:undefined))this._listeners[type]=this._listeners[type].filter(e=>e.fn!==fn);}
 function dispatchEvent(event){if(!event.target)event.target=this;event.currentTarget=this;for(const e of [...((Object.hasOwn(this,'_listeners')?this._listeners[event.type]:undefined)??[])]){if(e.once)this.removeEventListener(event.type,e.fn);if(typeof e.fn==='function')e.fn.call(this,event);else e.fn.handleEvent(event);}const handler=this['on'+event.type];if(typeof handler==='function')handler.call(this,event);if(event.bubbles&&!event._stop&&this.parentNode)this.parentNode.dispatchEvent(event);return !event.defaultPrevented;}
 class EventTarget {}
 for(const target of [globalThis,EventTarget.prototype])Object.assign(target,{addEventListener,removeEventListener,dispatchEvent});
 function Node(){throw new TypeError('Illegal constructor');}
 Node.prototype=p;
 Object.setPrototypeOf(p,EventTarget.prototype);
 Object.defineProperty(p,'constructor',{value:Node,writable:true,configurable:true});
 const nodeTypes=['ELEMENT','ATTRIBUTE','TEXT','CDATA_SECTION','ENTITY_REFERENCE','ENTITY',
  'PROCESSING_INSTRUCTION','COMMENT','DOCUMENT','DOCUMENT_TYPE','DOCUMENT_FRAGMENT','NOTATION'];
 for(const [index,name] of nodeTypes.entries()){
  for(const target of [Node,p])Object.defineProperty(target,name+'_NODE',{value:index+1,enumerable:true});
 }
 Object.defineProperty(globalThis,'Node',{value:Node,writable:true,configurable:true});
 function HTMLIFrameElement(){throw new TypeError('Illegal constructor');}
 Object.defineProperty(HTMLIFrameElement,Symbol.hasInstance,{value(node){
  return node instanceof Node&&node.nodeType===Node.ELEMENT_NODE&&node.tagName.toLowerCase()==='iframe'&&
   (node.namespaceURI===null||node.namespaceURI==='http://www.w3.org/1999/xhtml');
 }});
 Object.defineProperty(globalThis,'HTMLIFrameElement',{value:HTMLIFrameElement,writable:true,configurable:true});
 p.contains=function(node){
  for(let candidate=node;candidate instanceof Node;candidate=candidate.parentNode)
   if(candidate===this)return true;
  return false;
 };
 class CustomEvent extends Event {constructor(type,options={}){super(type,options);this.detail=options.detail??null;}}
 class MessageEvent extends Event {
  constructor(type,options={}){super(type,options);this.data=options.data??null;this.origin=options.origin??'';this.lastEventId=options.lastEventId??'';this.source=options.source??null;this.ports=options.ports??[];}
 }
 Object.assign(globalThis,{EventTarget,Event,CustomEvent,MessageEvent});
 class XMLHttpRequest extends EventTarget {
  #url;
  #headers=new Headers();
  #request;
  readyState=0;status=0;statusText='';responseURL='';
  responseType='';responseText='';response=null;
  timeout=0;withCredentials=false;onloadend=null;
  open(method,url,async=true,user,password){
   if(String(method).toUpperCase()!=='GET'||!async||user!=null||password!=null)
    throw new TypeError('Only asynchronous GET is supported');
   this.#url=new URL(url,document.baseURI).href;
   this.#headers=new Headers();this.#request=undefined;
   this.status=0;this.statusText='';this.responseURL='';this.responseText='';this.response=null;
   this.#ready(1);
  }
  #contentType='';
  #ready(state){this.readyState=state;this.dispatchEvent(new Event('readystatechange'));}
  setRequestHeader(name,value){
   if(this.readyState!==1||this.#request)throw new TypeError('Request has not been opened');
   name=String(name).toLowerCase();
   if(name!=='accept'&&name!=='x-app-id'&&name!=='x-base44-anonymous-id'&&name!=='x-origin-url')
    throw new TypeError('Unsupported request header: '+name);
   this.#headers.append(name,value);
  }
  getResponseHeader(name){return String(name).toLowerCase()==='content-type'&&this.#contentType?this.#contentType:null;}
  getAllResponseHeaders(){return this.#contentType?'content-type: '+this.#contentType+'\r\n':'';}
  send(body=null){
   if(this.readyState!==1||this.#request||body!=null||this.withCredentials||this.timeout||
      !['','text','json'].includes(this.responseType))throw new TypeError('Unsupported request options');
   const request={};this.#request=request;this.#contentType='';
   try{
    queueData(this.#url,this.#headers.get('x-app-id')??'',this.#headers.get('x-base44-anonymous-id')??'',
     this.#headers.get('x-origin-url')??'',(status,text,contentType,url)=>{
      if(this.#request!==request)return;
      this.#request=undefined;this.status=status;this.responseURL=url;this.#contentType=contentType;
      if(status){
       this.#ready(2);
       if(this.readyState!==2)return;
       this.responseText=text;
       if(this.responseType==='json'){try{this.response=JSON.parse(text);}catch{this.response=null;}}
       else this.response=text;
      }
      this.#ready(4);
      if(this.readyState!==4)return;
      this.dispatchEvent(new Event(status?'load':'error'));
      this.dispatchEvent(new Event('loadend'));
    });
   }catch(error){this.#request=undefined;throw error;}
  }
  abort(){
   if(!this.#request)return;
   this.#request=undefined;this.#contentType='';
   this.#ready(4);this.dispatchEvent(new Event('abort'));this.dispatchEvent(new Event('loadend'));
   if(this.readyState===4)this.readyState=0;
  }
 }
 globalThis.XMLHttpRequest=XMLHttpRequest;
 globalThis.postMessage=function(message,target='/'){
  if(target&&typeof target==='object'){
   if(target.transfer?.length)throw new TypeError('Message transfers are unavailable');
   target=target.targetOrigin??'/';
  }else if(arguments[2]?.length)throw new TypeError('Message transfers are unavailable');
  target=String(target);
  const origin=location.origin;
  if(target!=='*'&&target!=='/'&&new URL(target).origin!==origin)return;
  const data=message===undefined?undefined:JSON.parse(JSON.stringify(message));
  setTimeout(()=>globalThis.dispatchEvent(new MessageEvent('message',{data,origin,source:globalThis})),0);
 };
 Object.defineProperties(document,{defaultView:{value:globalThis},activeElement:{get:()=>document.body},
  // This browser has no rich-text editing commands.
  execCommand:{value:()=>false,writable:true,configurable:true}});
 Object.defineProperty(globalThis,'navigator',{value:Object.freeze({userAgent:'ApricoteWeb/0.1',language:'en',languages:Object.freeze(['en'])})});
 const words=node=>(node.getAttribute('class')??'').trim().split(/\s+/).filter(Boolean);
 Object.defineProperty(p,'classList',{get(){const node=this;return {contains(token){return words(node).includes(String(token));},add(...tokens){const a=words(node);for(const t of tokens)if(!a.includes(String(t)))a.push(String(t));node.setAttribute('class',a.join(' '));},remove(...tokens){node.setAttribute('class',words(node).filter(t=>!tokens.includes(t)).join(' '));},toggle(token,force){const found=this.contains(token);const on=force===undefined?!found:!!force;if(on)this.add(token);else this.remove(token);return on;},replace(a,b){if(!this.contains(a))return false;this.remove(a);this.add(b);return true;},toString(){return node.className;}};}});
 const cssName=name=>String(name).replace(/[A-Z]/g,c=>'-'+c.toLowerCase());
 Object.defineProperty(p,'style',{get(){const node=this;const read=()=>{const out=new Map();for(const entry of (node.getAttribute('style')??'').split(';')){const at=entry.indexOf(':');if(at>=0)out.set(entry.slice(0,at).trim(),entry.slice(at+1).trim());}return out;};const methods={getPropertyValue(name){return read().get(name)??'';},setProperty(name,value,priority=''){const a=read();a.set(name,String(value)+(priority==='important'?' !important':''));node.setAttribute('style',[...a].map(([k,v])=>k+':'+v).join(';'));},removeProperty(name){const a=read(),old=a.get(name)??'';a.delete(name);node.setAttribute('style',[...a].map(([k,v])=>k+':'+v).join(';'));return old;}};return new Proxy(methods,{get(target,key){if(key==='cssText')return node.getAttribute('style')??'';if(key in target)return target[key];if(typeof key==='symbol')return undefined;return methods.getPropertyValue(cssName(key));},set(target,key,value){if(key==='cssText')node.setAttribute('style',String(value));else methods.setProperty(cssName(key),value);return true;}});},set(value){this.setAttribute('style',String(value));}});
 Object.defineProperty(p,'children',{get(){return this.childNodes.filter(n=>n.nodeType===1);}});
 Object.defineProperty(p,'parentElement',{get(){const n=this.parentNode;return n?.nodeType===1?n:null;}});
 Object.defineProperty(p,'src',{
  get(){const value=this.getAttribute('src');if(value===null)return '';return resolveURL(value,document.baseURI)??value;},
  set(value){this.setAttribute('src',value);}
 });
 const observers=new Set();
 class MutationObserver {
  #callback;
  #targets=new Map();
  #records=[];
  #scheduled=false;
  constructor(callback){if(typeof callback!=='function')throw new TypeError('Observer callback required');this.#callback=callback;}
  observe(target,options){
   if(!p.isPrototypeOf(target)||!options?.childList)throw new TypeError('Child-list observation required');
   this.#targets.set(target,!!options.subtree);observers.add(this);
  }
  disconnect(){observers.delete(this);this.#targets.clear();this.takeRecords();}
  takeRecords(){const records=this.#records;this.#records=[];return records;}
  static record(target,addedNodes,removedNodes){
   for(const observer of observers){
    let matches=observer.#targets.has(target);
    for(let ancestor=target.parentNode;!matches&&ancestor;ancestor=ancestor.parentNode)
     matches=observer.#targets.get(ancestor)===true;
    if(!matches)continue;
    observer.#records.push({type:'childList',target,addedNodes,removedNodes});
    if(observer.#scheduled)continue;
    observer.#scheduled=true;
    Promise.resolve().then(()=>{
     observer.#scheduled=false;
     const records=observer.takeRecords();
     if(records.length)observer.#callback(records,observer);
    });
   }
  }
 }
 globalThis.MutationObserver=MutationObserver;
 for(const method of ['appendChild','insertBefore','removeChild']){
  const operation=p[method];
  p[method]=function(node,...args){
   if(!observers.size)return operation.call(this,node,...args);
   const previous=node?.parentNode,result=operation.call(this,node,...args);
   if(previous)MutationObserver.record(previous,[],[result]);
   if(method!=='removeChild')MutationObserver.record(this,[result],[]);
   return result;
  };
 }
 p.remove=function(){if(this.parentNode)this.parentNode.removeChild(this);};
 p.append=function(...items){for(const n of items)this.appendChild(typeof n==='string'?document.createTextNode(n):n);};
 // Parse once per selector, rather than once for every node in a query.
 const selectorCache=new Map(),nodeTags=new WeakMap();
 function nodeTag(node){let tag=nodeTags.get(node);if(tag===undefined){tag=node.tagName.toLowerCase();nodeTags.set(node,tag);}return tag;}
 function splitSelector(text,space){
  const parts=[];let start=0,depth=0,quote='';
  for(let i=0;i<text.length;i++){
   const c=text[i];
   if(c==='\\'){i++;continue;}
   if(quote){if(c===quote)quote='';continue;}
   if(c==='"'||c==="'")quote=c;
   else if(c==='('||c==='[')depth++;
   else if(c===')'||c===']'){if(--depth<0)throw new SyntaxError('Unbalanced selector');}
   else if(!depth&&(space?/\s/.test(c):c===',')){
    if(i>start)parts.push(text.slice(start,i));
    else if(!space)throw new SyntaxError('Empty selector');
    start=i+1;
   }
  }
  if(depth||quote)throw new SyntaxError('Unclosed selector');
  if(start<text.length)parts.push(text.slice(start));
  else if(!space)throw new SyntaxError('Empty selector');
  return parts;
 }
 function compound(selector){
  if(!selector)throw new SyntaxError('Empty selector');
  const tests=[],excludedTags=[];const tag=selector.match(/^(\*|[a-zA-Z][\w-]*)/);
  const requiredTag=tag&&tag[0]!=='*'?tag[0].toLowerCase():null;
  let rest=selector.slice(tag?.[0].length??0),requiredAttribute;
  while(rest){
   if(rest.startsWith(':not(')){
    let end=5,depth=1,quote='';
    for(;end<rest.length;end++){
     const c=rest[end];
     if(c==='\\'){end++;continue;}
     if(quote){if(c===quote)quote='';}
     else if(c==='"'||c==="'")quote=c;
     else if(c==='(')depth++;
     else if(c===')'&&!--depth)break;
    }
    if(depth)throw new SyntaxError('Unclosed :not selector');
    const argument=rest.slice(5,end).trim();
    if(/^[a-zA-Z][\w-]*(?:\s*,\s*[a-zA-Z][\w-]*)*$/.test(argument))excludedTags.push(...argument.toLowerCase().split(/\s*,\s*/));
    else{const excluded=compileSelector(argument);tests.push(node=>!excluded(node,true));}
    rest=rest.slice(end+1);continue;
   }
   const m=rest.match(/^([.#])([\w-]+)|^\[\s*([\w-]+)(?:\s*([~|^$*]?=)\s*(?:"([^"\\]*)"|'([^'\\]*)'|([\w-]+)))?\s*\]/);
   if(!m)throw new SyntaxError('Unsupported selector: '+selector);
   requiredAttribute??=m[3]??(m[1]==='#'?'id':'class');
   if(m[1]==='#')tests.push(node=>node.id===m[2]);
   else if(m[1]==='.')tests.push(node=>words(node).includes(m[2]));
   else tests.push(node=>{
    const value=node.getAttribute(m[3]),argument=m[5]??m[6]??m[7];
    if(value===null)return false;
    switch(m[4]){
     case undefined:return true;
     case '=':return value===argument;
     case '^=':return !!argument&&value.startsWith(argument);
     case '$=':return !!argument&&value.endsWith(argument);
     case '*=':return !!argument&&value.includes(argument);
     case '~=':return !!argument&&value.split(/[\t\n\f\r ]+/).includes(argument);
     case '|=':return value===argument||value.startsWith(argument+'-');
    }
   });
   rest=rest.slice(m[0].length);
  }
  const match=node=>{if(requiredTag||excludedTags.length){const name=nodeTag(node);if(requiredTag&&name!==requiredTag||excludedTags.includes(name))return false;}for(const test of tests)if(!test(node))return false;return true;};
  match.requiredAttribute=requiredAttribute;
  return match;
 }
 function compileSelector(selector){
  selector=String(selector);const cached=selectorCache.get(selector);if(cached)return cached;
  const requiredAttributes=[];
  const alternatives=splitSelector(selector,false).map(part=>{
   const pieces=splitSelector(part.trim(),true).map(compound);if(!pieces.length)throw new SyntaxError('Empty selector');
   requiredAttributes.push(pieces[pieces.length-1].requiredAttribute);
   return node=>{let index=pieces.length-1;if(!pieces[index](node))return false;while(index--){do{node=node.parentElement;}while(node&&!pieces[index](node));if(!node)return false;}return true;};
  });
  const match=(node,element=false)=>{if(!element&&node.nodeType!==1)return false;for(const test of alternatives)if(test(node))return true;return false;};
  if(requiredAttributes.every(name=>name===requiredAttributes[0]))match.requiredAttribute=requiredAttributes[0];
  if(selectorCache.size>=128)selectorCache.delete(selectorCache.keys().next().value);
  selectorCache.set(selector,match);return match;
 }
 p.matches=function(selector){return compileSelector(selector)(this);};
 p.querySelectorAll=function(selector){
  selector=String(selector);
  // Common lazy-background query: keep the entire tag-only filter native.
  if(/^\*(?::not\([a-zA-Z][\w-]*\))+$/.test(selector))return this.__queryExcludedTags([...selector.matchAll(/:not\(([^)]+)\)/g)].map(m=>m[1].toLowerCase()).join(','));
  const match=compileSelector(selector);return this.__queryAll(node=>match(node,true),match.requiredAttribute);};
 p.querySelector=function(selector){const match=compileSelector(selector);return this.__queryFirst(node=>match(node,true),match.requiredAttribute);};
 p.closest=function(selector){const match=compileSelector(selector);for(let n=this;n;n=n.parentElement)if(match(n))return n;return null;};
 p.getElementsByClassName=function(names){return this.querySelectorAll('.'+String(names).trim().split(/\s+/).join('.'));};
 globalThis.queueMicrotask=fn=>Promise.resolve().then(fn);
 let timerID=0;const timers=new Map();
 function schedule(fn,delay,repeat,args){if(typeof fn!=='function')throw new TypeError('timer callback must be a function');const id=++timerID;delay=Math.min(2147483647,Math.max(repeat?4:1,Number(delay)||0));timers.set(id,{fn,args,delay,repeat,at:Date.now()+delay});return id;}
 globalThis.setTimeout=(fn,delay=0,...args)=>schedule(fn,delay,false,args);
 globalThis.setInterval=(fn,delay=0,...args)=>schedule(fn,delay,true,args);
 globalThis.clearTimeout=globalThis.clearInterval=id=>timers.delete(Number(id));
 globalThis.performance={now:()=>Date.now()-performance.timeOrigin,timeOrigin:Date.now()};
 globalThis.requestAnimationFrame=fn=>setTimeout(()=>fn(performance.now()),16);
 globalThis.cancelAnimationFrame=clearTimeout;
 globalThis.__spiceosTakeTimer=()=>{
  const now=Date.now();
  for(const [id,timer] of timers){
   if(timer.at>now)continue;
   if(timer.repeat)timer.at=now+timer.delay;
   else timers.delete(id);
   return ()=>timer.fn(...timer.args);
  }
  return null;
 };
 document.readyState='loading';
})();
