'use strict';
const $=id=>document.getElementById(id), audio=$('audio');
let current=null, follow=true, captureHash=null, gallerySignature='', generation=0, cursor=null, scale=null, latestDashboard=null;
const text=(id,value)=>$(id).textContent=value??'—';
const fmt=ms=>`${Math.floor((ms||0)/60000)}:${String(Math.floor((ms||0)/1000)%60).padStart(2,'0')}`;
const svgNS='http://www.w3.org/2000/svg';
function svg(tag,attrs={},label){const node=document.createElementNS(svgNS,tag);for(const [k,v] of Object.entries(attrs))node.setAttribute(k,String(v));if(label!==undefined)node.textContent=label;return node;}
function piano(record){const host=$('roll');host.replaceChildren();const notes=record?.notes||[], pitched=notes.filter(n=>n.midi>0);cursor=null;scale=null;if(!pitched.length){host.textContent='No pitched notes yet';return;}
 const lo=Math.max(0,Math.min(...pitched.map(n=>n.midi))-1),hi=Math.min(127,Math.max(...pitched.map(n=>n.midi))+1),rows=hi-lo+1, rh=18,w=1000,left=57,top=12,h=rows*rh+42,duration=Math.max(1,record.duration_ms||0,...notes.map(n=>n.start_ms+n.duration_ms));
 const root=svg('svg',{viewBox:`0 0 ${w} ${h}`,'aria-hidden':'true'}); const x=t=>left+(w-left-14)*t/duration;scale=x;
 const names=['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B'];for(let m=hi;m>=lo;m--){let y=top+(hi-m)*rh;root.append(svg('rect',{x:0,y,width:w,height:rh,fill:[1,3,6,8,10].includes(m%12)?'#15141d':'#1e1c28'}),svg('text',{x:8,y:y+13,fill:'#b6b0c5','font-size':10},`${names[m%12]}${Math.floor(m/12)-1}`));}
 const step=Math.max(1,Math.ceil(duration/10000))*1000;for(let t=0;t<=duration;t+=step){root.append(svg('line',{x1:x(t),x2:x(t),y1:top,y2:top+rows*rh,stroke:'#45414f','stroke-width':.7}),svg('text',{x:x(t),y:h-10,fill:'#aaa4b5','font-size':10,'text-anchor':t?'middle':'start'},`${t/1000}s`));}
 for(const n of pitched){let y=top+(hi-n.midi)*rh;const rect=svg('rect',{x:x(n.start_ms),y:y+2,width:Math.max(1,x(n.duration_ms)-x(0)-1),height:rh-4,rx:3,fill:'#b8a5ff'});rect.append(svg('title',{},`${n.name} · ${n.frequency_hz} Hz · ${n.duration_ms} ms`));root.append(rect);}
 cursor=svg('line',{x1:left,x2:left,y1:top,y2:top+rows*rh,stroke:'#fff','stroke-width':2});root.append(cursor);host.append(root);}
function render(record){current=record;text('title',record.title);text('mood',record.mood);text('key',record.key);text('bpm',`${record.bpm} BPM`);text('duration',`${(record.duration_ms/1000).toFixed(1)} s`);text('events',record.notes.length);text('description',record.image_description);text('explanation',record.explanation);text('model',record.model);text('latency',Number.isFinite(record.api_latency_s)?`AI latency ${record.api_latency_s.toFixed(2)} s`:'');$('source').src=record.image_url;$('source').hidden=false;audio.src=record.audio_url;$('download').href=record.audio_url;$('download').hidden=false;$('replay').disabled=false;
 $('notes').replaceChildren(...record.notes.map((n,i)=>{const tr=document.createElement('tr');for(const v of [i+1,n.name||'Rest',`${n.frequency_hz} Hz`,`${n.start_ms} ms`,`${n.duration_ms} ms`]){const td=document.createElement('td');td.textContent=v;tr.append(td);}return tr;}));piano(record);updateTime();highlight();}
function updateTime(){text('playTime',`${fmt(audio.currentTime*1000)} / ${fmt(current?.duration_ms)}`);if(cursor&&scale){const x=scale(Math.min(current.duration_ms,audio.currentTime*1000||0));cursor.setAttribute('x1',x);cursor.setAttribute('x2',x);}}
for(const event of ['timeupdate','seeked','ended','loadedmetadata'])audio.addEventListener(event,updateTime);
$('replay').onclick=()=>{audio.currentTime=0;audio.play().catch(()=>{});};
function highlight(){for(const btn of $('gallery').querySelectorAll('button')){let selected=btn.dataset.id===current?.image_id;btn.classList.toggle('selected',selected);btn.setAttribute('aria-pressed',String(selected));}$('follow').textContent=follow?'Following latest':'Follow latest';}
async function select(id){follow=false;highlight();const token=++generation;try{const r=await fetch(`/api/compositions/${encodeURIComponent(id)}`,{cache:'no-store'});if(!r.ok)throw Error('Composition unavailable');const data=await r.json();if(token===generation)render(data);}catch(e){if(token===generation)text('connection','Could not load composition');}}
function drawGallery(records){const signature=JSON.stringify(records);if(signature===gallerySignature)return;gallerySignature=signature;text('count',`${records.length} compositions`);const host=$('gallery');host.replaceChildren();if(!records.length){host.textContent='Your compositions will appear here.';return;}for(const r of records){const button=document.createElement('button');button.type='button';button.dataset.id=r.image_id;const img=document.createElement('img');img.src=r.image_url;img.alt='';img.loading='lazy';const meta=document.createElement('div');meta.className='meta';const name=document.createElement('strong');name.textContent=r.title||'Untitled';const info=document.createElement('small');info.textContent=`${r.key||'—'} · ${r.bpm||'—'} BPM · ${fmt(r.duration_ms)}`;meta.append(name,info);button.append(img,meta);button.onclick=()=>select(r.image_id);host.append(button);}highlight();}
$('follow').onclick=()=>{follow=true;++generation;if(latestDashboard?.latest_composition&&current?.image_id!==latestDashboard.latest_composition.image_id)render(latestDashboard.latest_composition);highlight();};
let displayedCapture=null, loadedCapture=null, requestPending=false, apiOnline=false, previewError=false;
function reviewControls(){
 const cap=displayedCapture, waiting=cap?.state==='awaiting_confirmation';
 const ready=apiOnline&&!requestPending&&waiting&&loadedCapture===cap.review_id&&cap.remaining_seconds>0;
 $('confirmCapture').disabled=!(ready&&!cap.busy&&cap.remaining_attempts>0);
 $('discardCapture').disabled=!(apiOnline&&!requestPending&&waiting&&cap.remaining_seconds>0);
 const messages={awaiting_confirmation:cap?.busy?'Previous melody is still being generated.':`Review this image. Generate music sends it to Gemini. ${cap?.remaining_seconds??0}s left.`,generating:'Confirmed — Gemini is composing your melody…',completed:cap?.delivery==='broker_ack'?'Composition ready. Melody acknowledged by MQTT broker.':cap?.delivery==='publish_failed'?'Composition ready in browser; hardware delivery not confirmed.':'Composition ready in browser.',discarded:'Discarded. No image was sent to Gemini. Trigger IR again to retake.',expired:'Review expired. No image was sent to Gemini. Trigger IR again.',budget_reached:'Gemini attempt budget reached. Restart the interactive backend to reset it.',failed:'Generation failed. No automatic retry. Capture again if budget remains.',read_only:'Read-only server. Start muse_auto.py to enable confirmation.'};
 text('reviewMessage',!apiOnline?'Web API disconnected. Confirmation unavailable.':previewError?'Image preview failed. Confirmation disabled.':cap?messages[cap.state]||'Waiting for status.':'Waiting for a capture. Images are not sent to Gemini until you confirm.');
 text('reviewBudget',cap?.remaining_attempts===undefined?'':`${cap.remaining_attempts} Gemini attempts remaining`);
}
function showCapture(cap){
 const identity=cap?.review_id||cap?.sha256||null;
 if(identity!==captureHash){
  captureHash=identity;loadedCapture=null;previewError=false;$('reviewError').hidden=true;
  const previous=$('capture'),img=document.createElement('img');img.id='capture';img.alt=previous.alt;img.hidden=true;previous.replaceWith(img);$('emptyImage').hidden=false;text('emptyImage',cap?'Loading image…':'No capture yet');
  img.onload=()=>{if(captureHash!==identity||$('capture')!==img)return;loadedCapture=identity;img.hidden=false;$('emptyImage').hidden=true;reviewControls();};
  img.onerror=()=>{if(captureHash!==identity||$('capture')!==img)return;loadedCapture=null;previewError=true;img.hidden=true;$('emptyImage').hidden=false;text('emptyImage','Preview unavailable');reviewControls();};
  if(cap)img.src=cap.url;else img.removeAttribute('src');
 }
 displayedCapture=cap||null;
 const labels={awaiting_confirmation:'Awaiting confirmation',generating:'Composing',completed:'Composition available',discarded:'Discarded',expired:'Expired',budget_reached:'Budget reached',failed:'Generation failed',read_only:'Read-only preview'};
 text('imageStatus',cap?labels[cap.state]||'Captured':'Waiting for image');reviewControls();
}
async function decideCapture(action){
 const cap=displayedCapture;
 if(!cap?.review_id||requestPending||!apiOnline||cap.state!=='awaiting_confirmation'||(action==='confirm'&&loadedCapture!==cap.review_id))return;
 requestPending=true;$('reviewError').hidden=true;reviewControls();
 try{
  const r=await fetch(`/api/captures/${encodeURIComponent(cap.review_id)}/${action}`,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({sha256:cap.sha256})});
  const data=await r.json();if(!r.ok)throw Error(typeof data.detail==='string'?data.detail:'Review request failed');
  if(displayedCapture?.review_id===cap.review_id)showCapture(data);
 }catch(e){text('reviewError',e.message||'Request failed');$('reviewError').hidden=false;}
 finally{requestPending=false;reviewControls();}
}
$('confirmCapture').onclick=()=>decideCapture('confirm');
$('discardCapture').onclick=()=>decideCapture('discard');
async function poll(){try{const r=await fetch('/api/dashboard',{cache:'no-store'});if(!r.ok)throw Error('Backend unavailable');const data=await r.json();latestDashboard=data;apiOnline=true;text('connection','Web API online');$('connection').classList.add('online');if(!requestPending)showCapture(data.latest_capture);drawGallery(data.gallery||[]);if(follow&&data.latest_composition&&current?.image_id!==data.latest_composition.image_id){++generation;render(data.latest_composition);}highlight();}catch(e){apiOnline=false;text('connection','Web API disconnected');$('connection').classList.remove('online');reviewControls();}finally{setTimeout(poll,1000);}}
piano(null);reviewControls();poll();
