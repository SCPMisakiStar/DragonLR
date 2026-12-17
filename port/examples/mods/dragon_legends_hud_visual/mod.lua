-- Dragon Ball Legends HUD (visual-only): no controls, touch or camera hooks.
local floor,ceil,max,min=math.floor,math.ceil,math.max,math.min
local function clamp(v,a,b) return v<a and a or (v>b and b or v) end
local function rgba(r,g,b,a) return bt3.rgba(r,g,b,a or 255) end
local C={black=rgba(0,0,0,245),white=rgba(255,255,255,255),green=rgba(55,235,70,255),greenDark=rgba(12,120,28,255),cyan=rgba(45,245,245,255),blue=rgba(0,170,255,255),edge=rgba(0,0,0,255)}
local cardImage
local crops={{.34,.58,.51,.73},{.50,.58,.67,.73},{.66,.58,.83,.73},{.82,.58,.99,.73}}
local function poly(h,x,y,w,hh,cut,c) h.poly({x+cut,y,x+w,y,x+w-cut,y+hh,x,y+hh},c) end
local function health(h,x,y,w,hh,f,right,S)
 local ratio=clamp((f.hp or 0)/max(1,f.hp_max or 10000),0,1)
 h.fill(x,y,w,hh,rgba(0,0,0,255),2*S); h.fill(x+2*S,y+2*S,w-4*S,hh-4*S,rgba(85,20,20,255),S)
 if ratio>0 then h.gradient(x+2*S,y+2*S,(w-4*S)*ratio,hh-4*S,C.green,C.green,C.greenDark,C.greenDark) end
 h.rect(x,y,w,hh,C.edge,1.4*S)
 h.text(right and x+w or x,y-4*S,tostring(floor(max(0,f.hp or 0)+.5)),C.white,9*S,right and "right" or "left",{outline=C.black,outline_size=1.5*S,baseline=true})
end
local function portrait(h,side,f,cx,cy,r,S,flip)
 h.glow(cx,cy,r*1.35,rgba(0,210,255,55)); h.disc(cx,cy,r+2*S,C.black)
 h.portrait(side,cx-r+2*S,cy-r+2*S,(r-2*S)*2,(r-2*S)*2,{member=f.active or 1,head=1.25,flip=flip==true,window={x0=cx-r+2*S,y0=cy-r+2*S,x1=cx+r-2*S,y1=cy+r-2*S}})
 h.circle(cx,cy,r,C.cyan,2.1*S)
end
local function move(f,a,b,kind,button)
 for i=a,b do local m=f.moves and f.moves[i]; if m and m.name and m.name~="" and (not kind or m.kind==kind) and (not button or m.button==button) then return m end end
end
local function ki_cost(m) return m and tostring(ceil(max(0,m.cost or 0)/20000)) or "—" end
local function card(h,x,y,w,hh,i,label,cost,enabled,S)
 poly(h,x+S,y+2*S,w,hh,5*S,rgba(0,0,0,220)); local c=crops[i]
 if cardImage then h.image(cardImage,x,y,w,hh,{u0=c[1],v0=c[2],u1=c[3],v1=c[4]})
 else poly(h,x,y,w,hh,5*S,rgba(35,55,80,245)); h.rect(x,y,w,hh,C.white,S) end
 local bx=x+w-8*S
 h.poly({bx-5*S,y+S,bx+5*S,y+S,bx+4*S,y+10*S,bx-6*S,y+13*S,bx-7*S,y+5*S},enabled and C.cyan or rgba(100,115,125,230))
 h.text(bx-1*S,y+8*S,cost,C.black,7*S,"center",{outline=C.white,outline_size=.5*S,baseline=true})
 h.text(x+w/2,y+hh+3*S,label,C.white,6.5*S,"center",{outline=C.black,outline_size=S,fit=w+4*S})
end
local function skill_gauge(h,f,cx,cy,r,S)
 local n=max(0,f.blast or 0); local ratio=clamp(n/max(1,f.blast_max or 100000),0,1)
 h.glow(cx,cy,r*1.55,rgba(0,180,255,75)); h.disc(cx,cy,r+3*S,C.black); h.circle(cx,cy,r,rgba(12,28,50,255),4*S)
 local pts={}; for i=0,48 do local a=-math.pi/2+2*math.pi*ratio*i/48; pts[#pts+1]={cx+math.cos(a)*(r-2*S),cy+math.sin(a)*(r-2*S)} end
 if #pts>1 then h.path(pts,C.blue,4*S) end
 local stock=floor(n/100000); h.text(cx,cy+4*S,tostring(stock),C.white,13*S,"center",{outline=C.black,outline_size=2*S,baseline=true})
 poly(h,cx+r+4*S,cy-8*S,27*S,16*S,4*S,C.black); h.text(cx+r+17*S,cy+3*S,tostring(stock),C.white,10*S,"center",{outline=C.black,outline_size=S,baseline=true})
end
local ok,img=pcall(function() return bt3.image("cards.png") end)
if ok then cardImage=img end
return {
 name="Dragon Ball Legends HUD (visual)",version="1.0",author="Alxcs",
 description="HUD visual de Legends: retratos, vida, cuatro cartas, coste y medidor de puntos de habilidad. Sin cambios de gameplay.",
 settings={{id="scale",label="Escala del HUD",type="slider",min=80,max=120,step=5,default=100},{id="show_names",label="Mostrar nombres de técnicas",type="toggle",default=true}},
 on_hud=function(h,game)
  if not game.battle or not game.hud_shown then return end
  local W,H=h.w,h.h; local S=(H/448)*(bt3.setting("scale")/100); local p1,p2=game.fighters[1],game.fighters[2]
  if not p1 or not p2 then return end
  h.hide_game("gauges","timer","combo","prompt","skill_panel")
  health(h,8*S,9*S,W-16*S,9*S,p2,true,S); h.text(8*S,22*S,"PLAYER 2",C.white,6.5*S,"left",{outline=C.black,outline_size=S})
  portrait(h,2,p2,W-25*S,48*S,20*S,S,true)
  health(h,8*S,H-20*S,W-16*S,10*S,p1,false,S); h.text(8*S,H-31*S,"PLAYER 1",C.white,6.5*S,"left",{outline=C.black,outline_size=S})
  portrait(h,1,p1,25*S,H-65*S,20*S,S,false)
  local b2=move(p1,3,4,"special","triangle"); local b1=move(p1,1,2,nil,"triangle")
  local sk=move(p1,1,2,"skill","circle"); local ult=move(p1,5,5,"ultimate",nil)
  local gap=3*S; local cw=(W-16*S-3*gap)/4; local ch=43*S; local cy=H-128*S
  local data={{"BLAST 2",ki_cost(b2),b2~=nil},{"BLAST 1",ki_cost(b1),b1~=nil},{"HABILIDAD",sk and tostring(ceil(max(0,sk.cost or 0)/100000)) or "—",sk~=nil},{"ULTIMATE","10",ult~=nil}}
  for i,d in ipairs(data) do card(h,8*S+(i-1)*(cw+gap),cy,cw,ch,i,d[1],d[2],d[3],S) end
  skill_gauge(h,p1,37*S,H-177*S,17*S,S)
  if bt3.setting("show_names") then local m=b2 or b1; if m and m.name and m.name~="" then h.text(W/2,cy-7*S,m.name,C.white,7*S,"center",{outline=C.black,outline_size=1.2*S,fit=W-18*S}) end end
 end
}
