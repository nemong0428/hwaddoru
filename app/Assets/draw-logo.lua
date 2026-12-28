-- Hwaddoru pixel emblem, drawn in the running Aseprite app. Created by nemong.
-- The source sprite keeps the planet, orbit and starlight on separate layers.
local base = app.fs.filePath(app.scriptPath) .. app.fs.pathSeparator
local s = Sprite(32,32,ColorMode.RGB)
local function rgba(hex) return app.pixelColor.rgba(tonumber(hex:sub(1,2),16),tonumber(hex:sub(3,4),16),tonumber(hex:sub(5,6),16),255) end
local C={dark=rgba('443f61'),shade=rgba('5b5279'),blue=rgba('5b7eaa'),cyan=rgba('85daeb'),light=rgba('d5e7eb')}
local function layer(name,fn)
 local l=s:newLayer();l.name=name;local image=Image(32,32,ColorMode.RGB);image:clear();fn(image);s:newCel(l,1,image,Point(0,0))
end
local function pixel(i,x,y,c) if x>=0 and y>=0 and x<32 and y<32 then i:drawPixel(x,y,c) end end
local function ring(i,front)
 local a=-0.46;local cs=math.cos(a);local sn=math.sin(a)
 for y=2,29 do for x=1,30 do
  local dx=x-15.5;local dy=y-16;local u=dx*cs+dy*sn;local v=-dx*sn+dy*cs
  local r=(u/14.4)^2+(v/4.7)^2;local inner=(u/12.5)^2+(v/2.8)^2
  if r<=1 and inner>=1 and ((front and v>=0) or (not front and v<0)) then pixel(i,x,y,front and (v>3.4 and C.blue or C.cyan) or C.shade) end
 end end
end
app.transaction('Draw Hwaddoru emblem',function()
 s.layers[1].name='Canvas'
 layer('Orbit - back',function(i)ring(i,false)end)
 layer('Planet',function(i)
  for y=7,25 do for x=7,25 do
   local dx=x-16;local dy=y-16;local d=dx*dx+dy*dy
   if d<=82 then
    local c=C.blue
    if d>65 then c=C.dark elseif dx+dy>4 then c=C.shade elseif dx+dy< -5 then c=C.cyan end
    pixel(i,x,y,c)
   end
  end end
  for x=12,16 do pixel(i,x,9,C.light) end
  pixel(i,11,10,C.light);pixel(i,10,11,C.light)
 end)
 layer('Orbit - front',function(i)ring(i,true)end)
 layer('Starlight',function(i)
  local x,y=26,5
  pixel(i,x,y,C.light);pixel(i,x-1,y,C.cyan);pixel(i,x+1,y,C.cyan);pixel(i,x,y-1,C.cyan);pixel(i,x,y+1,C.cyan)
  pixel(i,5,25,C.blue)
 end)
end)
s:saveAs(base..'hwaddoru-logo.aseprite')
s:saveCopyAs(base..'hwaddoru-logo.png')
local icon=Image(s);icon:resize{width=512,height=512,method='nearest'};icon:saveAs(base..'icon.png')
app.activeSprite=s
app.command.FitScreen()
print('Hwaddoru logo saved: layered Aseprite + 32px PNG + 512px icon')
