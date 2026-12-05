// Exercise the large, repeated queries used by background lazy loaders.
{
 if(location.href!=='https://example.test/page'||location.pathname!=='/page'||document.location!==location)
  throw Error('document location');
 const uri=new URL('../resource?x=1#fragment',location);
 if(uri.href!=='https://example.test/resource?x=1#fragment'||uri.origin!==location.origin||
    new URLSearchParams('?x=a+b&x=%2B').getAll('x').join(',')!=='a b,+')throw Error('URL components');
 const params=new URLSearchParams('?x=a+b&x=%2B&state=gone');
 params.delete('x','a b');params.delete('state');params.append('shown','a b');
 if(params.toString()!=='x=%2B&shown=a+b')throw Error('URL query serialization');
 const headers=new Headers({'X-Test':' first '});
 headers.append('x-test','second');
 if(headers.get('X-TEST')!=='first, second'||new Headers(headers).get('x-test')!=='first, second')throw Error('Headers');
 let invalid=false;try{headers.set('x-test','first\r\nInjected: yes');}catch(e){invalid=e instanceof TypeError;}
 if(!invalid)throw Error('Header injection validation');
 history.pushState({screen:2},'', '/second#item');
 if(history.state.screen!==2||history.length!==2||location.pathname!=='/second'||location.hash!=='#item')
  throw Error('same-document history');
 history.replaceState(null,'','/page');
 if(history.state!==null||history.length!==2||document.URL!=='https://example.test/page')throw Error('history replacement');
 let eventDetail;
 const target=new EventTarget();
 target.addEventListener('probe',event=>{eventDetail=event.detail;},{once:true});
 target.dispatchEvent(new CustomEvent('probe',{detail:42}));
 target.dispatchEvent(new CustomEvent('probe',{detail:0}));
 if(eventDetail!==42||document.defaultView!==window)throw Error('EventTarget');
 const random=new Uint8Array(260).fill(123),view=random.subarray(1,259);
 if(crypto.getRandomValues(view)!==view||random[0]!==123||random[259]!==123||view.every(n=>n===123))
  throw Error('random values must fill only the typed array view');
 for(const invalidArray of [new Float32Array(1),new Uint8Array(65537)]){
  let rejected=false;try{crypto.getRandomValues(invalidArray);}catch(e){rejected=e instanceof TypeError||e instanceof RangeError;}
  if(!rejected)throw Error('invalid random value array');
 }
 const nativeRemove=Storage.prototype.removeItem;
 let removed;
 Storage.prototype.removeItem=function(name){removed=this.getItem(name);return nativeRemove.call(this,name);};
 localStorage.setItem('state',42);localStorage.removeItem('state');Storage.prototype.removeItem=nativeRemove;
 if(removed!=='42'||localStorage.getItem('state')!==null||sessionStorage.length!==0)throw Error('Storage methods');
 const container=document.createElement('div'),badge=document.createElement('div');
 const svg=document.createElementNS('http://www.w3.org/2000/svg','svg');
 if(!(svg instanceof Node)||!(svg instanceof EventTarget)||svg.nodeType!==Node.ELEMENT_NODE||
    document.createTextNode('text').TEXT_NODE!==3||document.execCommand('enableObjectResizing')!==false)
  throw Error('Node identity and disabled editing commands');
 const frame=document.createElement('iframe');
 container.appendChild(frame);
 if(!(frame instanceof HTMLIFrameElement)||svg instanceof HTMLIFrameElement||
    !container.contains(frame)||frame.contains(container))throw Error('iframe type and node containment');
 if(svg.ownerDocument!==document||svg.namespaceURI!=='http://www.w3.org/2000/svg'||
    document.createDocumentFragment().nodeType!==11||document.createComment('test').nodeType!==8)throw Error('DOM node factories');
 badge.innerHTML='<style>.probe {color: red}</style><button id="dismiss">Dismiss</button>';
 if(badge.querySelector('#dismiss')?.textContent!=='Dismiss'||!badge.querySelector('style'))throw Error('HTML fragment');
 badge.id='demo-edit-badge';badge.setAttribute('style','z-index: 999999');
 let observed=false;
 const observer=new MutationObserver(records=>{
  observed=records.length===3&&records[0].addedNodes[0]===badge;
  observer.disconnect();
 });
 observer.observe(container,{childList:true,subtree:true});
 container.appendChild(badge);
 if(container.querySelector('[id^="demo-edit-"][id$="-badge"][style*="z-index: 999999"]')!==badge||
    container.querySelector('[id^=""]')!==null)throw Error('attribute operators');
 const sibling=document.createElement('span');sibling.setAttribute('title','direct');
 container.appendChild(sibling);
 if(container.querySelectorAll('div[id],span[title]').length!==2||container.querySelector('span,[style]')!==badge)
  throw Error('selector alternatives use different candidate attributes');
 container.removeChild(sibling);
 Promise.resolve().then(()=>{if(observed)globalThis.compatibilityAPIsPassed=true;});
}
// SCRIPT
const __query={steps:0};
{
 const root=document.createElement('section');
 const probe=document.getElementById('probe');
 document.body.appendChild(root);
 const nodes=[];
 for(let i=0;i<4000;i++){
  const node=document.createElement(i%4===0?'br':'div');
  node.className='lazy';node.setAttribute('data-kind',i%2?'odd':'even');
  root.appendChild(node);nodes.push(node);
 }
 Object.assign(__query,{root,nodes,probe});
}
// SCRIPT
 {
  const {root,nodes}=__query;
  const matches=root.querySelectorAll('*:not(br):not(hr):not(iframe):not(pre)');
  if(matches.length!==3000||matches[0]!==nodes[1]||matches[2999]!==nodes[3999])throw Error('large negation query');
  if(root.querySelectorAll('div.lazy[data-kind="odd"]').length!==2000)throw Error('compound query');
  __query.steps++;
 }
// SCRIPT
 {
  const {root,nodes}=__query;
  const matches=root.querySelectorAll('*:not(br):not(hr):not(iframe):not(pre)');
  if(matches.length!==3000||matches[0]!==nodes[1]||matches[2999]!==nodes[3999])throw Error('large negation query');
  if(root.querySelectorAll('div.lazy[data-kind="odd"]').length!==2000)throw Error('compound query');
  __query.steps++;
 }
// SCRIPT
{
 const {root,nodes,probe}=__query;
 if(!globalThis.compatibilityAPIsPassed)throw Error('browser compatibility APIs');
 if(__query.steps!==2)throw Error('prior query script failed');
 if(root.querySelector('.lazy')!==nodes[0])throw Error('first match');
 const nested=document.createElement('span');nodes[1].appendChild(nested);
 if(root.querySelectorAll('section div span')[0]!==nested)throw Error('descendant query');
 if(root.querySelectorAll('*:not(br, hr):not([data-kind="even"])').length!==2001)throw Error('selector list negation');
 if(root.querySelectorAll('[data-kind="even odd"]').length)throw Error('quoted whitespace');
 for(const selector of ['', 'div,', '*:not()', '*:not(br', 'div[']){
  let threw=false;try{root.querySelectorAll(selector);}catch(e){threw=e instanceof SyntaxError;}
  if(!threw)throw Error('invalid selector accepted: '+selector);
 }
 if(root.querySelectorAll('.updated').length)throw Error('initial cached matcher');
 nodes[1].className='updated';
 if(root.querySelectorAll('.updated')[0]!==nodes[1])throw Error('cached matcher reads current attributes');
 let overflow;try{(function recurse(){recurse();})();}catch(e){overflow=e;}
 if(!(overflow instanceof RangeError))throw Error('unbounded recursion');
 root.remove();
 probe.setAttribute('data-queries','yes');
}
