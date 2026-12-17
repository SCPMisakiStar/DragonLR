-- Dragon Ball Legends HUD: compose only the three supplied 272 assets.
-- The PNGs are drawn as full-screen transparent layers; no card art or frames are recreated.
local floor,ceil,max,min=math.floor,math.ceil,math.max,math.min
local function clamp(v,a,b) return v<a and a or (v>b and b or v) end
local function rgba(r,g,b,a) return bt3.rgba(r,g,b,a or 255) end
local white=rgba(255,255,255,255)
local black=rgba(0,0,0,255)
local cyan=rgba(45,245,245,255)
local blue=rgba(0,170,255,255)

local layers={}
local function load(name)
 local ok,img=pcall(function() return bt3.image(name) end)
 if ok then return img end
 return nil
end
-- These are byte-for-byte copies of the user's original files in port/assets.
layers[1]=load("272_83943.png")
layers[2]=load("cards.png") -- original 272_84008.png, retained under the copied mod filename
layers[3]=load("272_84018.png")

local function move(f,a,b,kind,button)
 for i=a,b do
  local m=f.moves and f.moves[i]
  if m and m.name and m.name~="" and (not kind or m.kind==kind) and (not button or m.button==button) then return m end
 end
end
local function ki_cost(m)
 return m and tostring(ceil(max(0,m.cost or 0)/20000)) or "—"
end
local function draw_portrait(h,side,f,cx,cy,size,flip)
 h.portrait(side,cx-size/2,cy-size/2,size,size,{
  member=f.active or 1,head=1.25,flip=flip==true,
  window={x0=cx-size/2,y0=cy-size/2,x1=cx+size/2,y1=cy+size/2}
 })
end
local function draw_health_fill(h,x,y,w,hh,f,S)
 local ratio=clamp((f.hp or 0)/max(1,f.hp_max or 10000),0,1)
 if ratio>0 then
  h.gradient(x,y,w*ratio,hh,rgba(55,235,70,255),rgba(55,235,70,255),rgba(12,120,28,255),rgba(12,120,28,255))
 end
end
local function draw_skill_gauge(h,f,cx,cy,r,S)
 local n=max(0,f.blast or 0)
 local ratio=clamp(n/max(1,f.blast_max or 100000),0,1)
 local pts={}
 for i=0,48 do
  local a=-math.pi/2+2*math.pi*ratio*i/48
  pts[#pts+1]={cx+math.cos(a)*(r-1*S),cy+math.sin(a)*(r-1*S)}
 end
 if #pts>1 then h.path(pts,blue,3*S) end
 local stock=floor(n/100000)
 h.text(cx,cy+4*S,tostring(stock),white,13*S,"center",{outline=black,outline_size=2*S,baseline=true})
 h.text(cx+r+16*S,cy+3*S,tostring(stock),white,10*S,"center",{outline=black,outline_size=S,baseline=true})
end

return {
 name="Dragon Ball Legends HUD (original asset layers)",version="1.1",author="Alxcs",
 description="HUD visual de Legends compuesto con los tres PNG originales 272, superpuestos a pantalla completa. Sin cambios de gameplay.",
 settings={{id="scale",label="Escala del HUD",type="slider",min=80,max=120,step=5,default=100}},
 on_hud=function(h,game)
  if not game.battle or not game.hud_shown then return end
  local W,H=h.w,h.h
  local S=(H/448)*(bt3.setting("scale")/100)
  local p1,p2=game.fighters[1],game.fighters[2]
  if not p1 or not p2 then return end

  -- Compose the original transparent PNG layers at identical full-screen bounds.
  for i=1,3 do if layers[i] then h.image(layers[i],0,0,W,H) end end

  h.hide_game("gauges","timer","combo","prompt","skill_panel")

  -- Dynamic life fills occupy the empty interiors already present in the supplied art.
  draw_health_fill(h,10*S,11*S,W-20*S,5*S,p2,S)
  draw_health_fill(h,10*S,H-53*S,W-20*S,5*S,p1,S)

  -- Character portraits are rendered by the game's portrait API inside the supplied rings.
  draw_portrait(h,2,p2,W-42*S,43*S,34*S,true)
  draw_portrait(h,1,p1,23*S,H-101*S,34*S,false)

  local blast2=move(p1,3,4,"special","triangle")
  local blast1=move(p1,1,2,nil,"triangle")
  local skill=move(p1,1,2,"skill","circle")
  local ultimate=move(p1,5,5,"ultimate",nil)
  local costs={
   {ki_cost(blast2),blast2~=nil},
   {ki_cost(blast1),blast1~=nil},
   {skill and tostring(ceil(max(0,skill.cost or 0)/100000)) or "—",skill~=nil},
   {"10",ultimate~=nil}
  }
  local card_x={43,87,132,178}
  local card_y=294*S
  for i,d in ipairs(costs) do
   h.text(card_x[i]*S,card_y,d[1],white,8*S,"center",{outline=black,outline_size=1.2*S,baseline=true})
  end

  draw_skill_gauge(h,p1,34*S,H-203*S,16*S,S)

  local shown=blast2 or blast1
  if shown and shown.name and shown.name~="" then
   h.text(W/2,H-163*S,shown.name,white,7*S,"center",{outline=black,outline_size=1.2*S,fit=W-18*S})
  end
  h.text(W-12*S,7*S,tostring(floor(max(0,p2.hp or 0)+.5)),white,9*S,"right",{outline=black,outline_size=1.5*S,baseline=true})
 end
}
