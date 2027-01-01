#!/usr/bin/env python3
"""Writes automation/fxstudio/originals.txt, the effects made for the studio.

usage: originals.py [folder with <id>.jpg files made by strips.py]

All sizes depend on the height of the font (u(80) is one line height), all
shapes are centred on 0,0 so that they grow and turn around their middle, and
text effects start and end with the look of the style, so that everything can
be combined with everything else.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pictures

U = ('code once', 0, 'function u(x) return math.floor(x * orgline.height / 80 * 10 + .5) / 10 end; '
     'function r(a, b) return math.random(math.floor(a * 100), math.floor(b * 100)) / 100 end')

STAR = 'm 0 -40 b 3 -7 7 -3 40 0 b 7 3 3 7 0 40 b -3 7 -7 3 -40 0 b -7 -3 -3 -7 0 -40'
DOT = 'm -20 0 b -20 -11 -11 -20 0 -20 b 11 -20 20 -11 20 0 b 20 11 11 20 0 20 b -11 20 -20 11 -20 0'
HEART = 'm 0 32 b -40 0 -40 -32 -20 -32 b -8 -32 0 -24 0 -16 b 0 -24 8 -32 20 -32 b 40 -32 40 0 0 32'
PETAL = 'm 0 -30 b 24 -18 20 14 0 30 b -20 14 -24 -18 0 -30'
NOTE = 'm -6 26 b -26 32 -30 10 -8 10 l -8 -32 l 22 -24 l 22 -10 l -2 -17 l -2 16 b -2 22 -4 25 -6 26'
SQUARE = 'm -15 -15 l 15 -15 l 15 15 l -15 15'
SNOW = 'm -2 -30 l 2 -30 l 2 -4 l 24 -17 l 26 -13 l 4 0 l 26 13 l 24 17 l 2 4 l 2 30 l -2 30 l -2 4 l -24 17 l -26 13 l -4 0 l -26 -13 l -24 -17 l -2 -4'

P = r'{\an5\pos($center,$middle)'
# Entrance: every syllable starts a bit later than the one before it
IN = '!retime("start2syl",-450+math.min(($si-1)*40,$start),0)!'
SING = '!retime("syl",0,0)!'
# Disappearing: the text waits until the end of the line, T is the time at which it starts to go
OUT = '!retime("syl2end",0,450+($si-1)*35)!'
T0, T1 = '!$ldur-$end+($si-1)*35!', '!$ldur-$end+($si-1)*35+450!'
def out(tags, extra=''): return OUT + r'{\an5' + (extra or r'\pos($center,$middle)') + tags.replace('T0', T0).replace('T1', T1) + '}'

SYL = 'template syl noblank'
def fx(n): return 'template syl noblank notext loop %d' % n
def line(n): return 'template pre-line notext loop %d' % n

# title, phase, kind, tags, needs MOD, random, rows (effect, layer, text), group of the simple view
E = []
def add(title, phase, kind, tags, *rows, mod=False, rnd=False, group=''): E.append((title, phase, kind, tags, mod, rnd, rows, group))

# ------------------------------------------------------------ entrance, text
add('轻落', 'in', 'text', '移动,模糊,淡入淡出',
    (SYL, 0, IN + r'{\an5\move($center,!$middle-u(26)!,$center,$middle,0,420)\blur8\fad(260,0)\t(0,420,.6,\blur0)}'))
add('弹出', 'in', 'text', '缩放,淡入淡出',
    (SYL, 0, IN + P + r'\fad(80,0)\fscx20\fscy20\t(0,190,\fscx122\fscy122)\t(190,310,\fscx93\fscy93)\t(310,420,\fscx100\fscy100)}'))
add('翻牌', 'in', 'text', '旋转,淡入淡出',
    (SYL, 0, IN + P + r'\fad(120,0)\fry-100\t(0,430,.5,\fry0)}'))
add('烟雾凝聚', 'in', 'text', '模糊,缩放,淡入淡出',
    (SYL, 0, IN + P + r'\fad(300,0)\blur18\fscx150\fscy150\t(0,430,.5,\blur0\fscx100\fscy100)}'))
add('四面归位', 'in', 'text', '移动,旋转,淡入淡出',
    (SYL, 0, IN + r'{\an5\move(!$center+u(r(-130,130))!,!$middle+u(r(-90,90))!,$center,$middle,0,430)\fad(150,0)\frz!r(-120,120)!\t(0,430,.6,\frz0)}'), rnd=True)
add('上下拼合', 'in', 'text', '裁剪,移动',
    (SYL + ' loop 2', 0, IN + r'{\an5\move(!$center+(j==1 and -1 or 1)*u(40)!,$middle,$center,$middle,0,400)\fad(200,0)'
     r'\clip(0,!j==1 and 0 or $middle!,20000,!j==1 and $middle or 20000!)}'))
add('霓虹点亮', 'in', 'text', '频闪,发光',
    (SYL, 0, IN + P + r'\alpha&HFF&\t(!r(20,60)!,!r(61,80)!,\alpha&H30&)\t(!r(100,130)!,!r(131,150)!,\alpha&HD0&)\t(!r(190,230)!,!r(231,250)!,\alpha&H20&)\t(!r(270,290)!,!r(291,300)!,\alpha&HA0&)\t(360,380,\alpha&H00&)}'),
    ('template syl noblank', 0, IN + P + r'\1a&HFF&\4a&HFF&\3c&HFFC060&\bord6\blur10\3a&HFF&\t(360,380,\3a&H40&)\t(380,$dur,\3a&HFF&)}'), rnd=True)
add('卷帘升起', 'in', 'text', '裁剪,移动',
    (SYL, 0, IN + r'{\an5\move($center,!$middle+$height!,$center,$middle,0,430)\clip(0,!$top-u(12)!,20000,!$bottom+u(6)!)}'))
add('拉伸入场', 'in', 'text', '缩放,模糊,淡入淡出',
    (SYL, 0, IN + P + r'\fad(150,0)\fscx320\fscy30\blur6\t(0,300,.5,\fscx92\fscy108\blur0)\t(300,430,\fscx100\fscy100)}'))

# ------------------------------------------------------------- entrance, rest
add('星点汇聚', 'in', 'particle', '移动,缩放,淡入淡出',
    U, (fx(8), 1, r'!retime("start2syl",-450+math.min(($si-1)*40,$start)+math.random(0,120),0)!!retime("set",line.start_time,line.start_time+450)!'
     r'{\an7\move(!$center+u(r(-80,80))!,!$middle+u(r(-80,80))!,!$center+u(r(-14,14))!,!$middle+u(r(-14,14))!)\bord0\shad0\blur1\1c&HFFFFFF&\fscx!u(r(35,75))!\fscy!u(r(35,75))!\fad(120,160)\t(\fscx0\fscy0\frz90)\p1}' + STAR), rnd=True)
add('光环收拢', 'in', 'shape', '缩放,模糊,淡入淡出',
    U, ('template syl noblank notext', 1, r'!retime("start2syl",-450+math.min(($si-1)*40,$start),0)!!retime("set",line.start_time,line.start_time+450)!'
     r'{\an7\pos($center,$middle)\1a&HFF&\3c&HFFD28A&\bord!u(2)!\shad0\blur2\fad(150,120)\fscx!u(420)!\fscy!u(420)!\t(0,450,.6,\fscx!u(60)!\fscy!u(60)!)\p1}' + DOT))
add('光尘飘入', 'in', 'particle', '移动,模糊,淡入淡出',
    U, (fx(10), 0, r'!retime("start2syl",-450+math.min(($si-1)*40,$start)+math.random(0,200),0)!!retime("set",line.start_time,line.start_time+math.random(500,900))!'
     r'{\an7\move(!$center+u(r(-60,20))!,!$middle+u(r(10,60))!,!$center+u(r(-10,50))!,!$middle-u(r(5,55))!)\bord0\shad0\blur!r(1,4)!\1c&H8FE3FF&\fscx!u(r(15,45))!\fscy!u(r(15,45))!\fad(200,300)\p1}' + DOT), rnd=True)

# ------------------------------------------------------------ while sung, text
add('亮起回落', 'sing', 'text', '变色,缩放',
    (SYL, 1, SING + P + r'\t(0,!$dur*.3!,\1c&H5AD2FF&\fscx118\fscy118)\t(!$dur*.3!,$dur,\1c!line.styleref.color1!\fscx100\fscy100)}'))
add('轻跳', 'sing', 'text', '移动',
    (SYL, 1, SING + P + r'\org(!$center-10000!,$middle)\t(0,!$dur*.35!,.6,\frz!u(16)*.00573!)\t(!$dur*.35!,$dur,1.6,\frz0)}'))
add('扫光填色', 'sing', 'text', '裁剪,变色',
    (SYL, 1, SING + P + '}'),
    (SYL, 2, SING + P + r'\1c&H4FC3FF&\clip(!$left-u(6)!,0,!$left-u(6)!,20000)\t(0,!$dur*.9!,\clip(!$left-u(6)!,0,!$right+u(6)!,20000))\fad(0,!math.min(120,$dur*.3)!)}'))
add('辉光脉冲', 'sing', 'text', '发光,模糊',
    (SYL, 2, SING + P + '}'),
    (SYL, 1, r'!retime("syl",0,250)!' + P + r'\1c&HFFB45A&\3c&HFFB45A&\shad0\bord!u(5)!\blur12\fad(60,300)\t(0,!$dur*.4!,\bord!u(9)!)}'), rnd=False)
add('重击', 'sing', 'text', '缩放,抖动',
    (SYL, 1, SING + P + r'\fscx165\fscy165\t(0,90,\fscx96\fscy96)\t(90,160,\fscx100\fscy100)'
     r'\t(60,95,\frz!r(3,7)!)\t(95,130,\frz!r(-7,-3)!)\t(130,170,\frz!r(1,3)!)\t(170,210,\frz0)}'), rnd=True)
add('残影扩散', 'sing', 'text', '缩放,淡入淡出',
    (SYL, 2, SING + P + '}'),
    (SYL + ' loop 3', 1, r'!retime("syl",(j-1)*70,350)!' + P + r'\bord0\shad0\1c&HFFD9A0&\1a&H90&\fad(0,300)\t(0,!350+$dur*.5!,.7,\fscx!150+j*18!\fscy!150+j*18!)}'))
add('转体', 'sing', 'text', '旋转,变色',
    (SYL, 1, SING + P + r'\t(0,!math.min($dur,500)!,.7,\fry360)\t(0,!math.min($dur,500)*.5!,\1c&HB57BFF&)\t(!math.min($dur,500)*.5!,!math.min($dur,500)!,\1c!line.styleref.color1!)}'))
add('果冻', 'sing', 'text', '缩放,变形',
    (SYL, 1, SING + P + r'\t(0,!$dur*.18!,\fscx125\fscy78)\t(!$dur*.18!,!$dur*.4!,\fscx86\fscy118)\t(!$dur*.4!,!$dur*.65!,\fscx107\fscy95)\t(!$dur*.65!,$dur,\fscx100\fscy100)}'))
add('描边呼吸', 'sing', 'text', '变色,发光',
    (SYL, 1, SING + P + r'\t(0,!$dur*.4!,\3c&H3C7DFF&\bord!line.styleref.outline+u(3)!\blur3)\t(!$dur*.4!,$dur,\3c!line.styleref.color3!\bord!line.styleref.outline!\blur0)}'))

# ------------------------------------------------------------ while sung, rest
add('星火迸发', 'sing', 'particle', '移动,缩放,淡入淡出',
    U, (fx(14), 2, r'!retime("syl",0,0)!!retime("set",line.start_time,line.start_time+math.random(400,800))!'
     r'{\an7\move(!$center+u(r(-10,10))!,!$middle+u(r(-10,10))!,!$center+u(r(-85,85))!,!$middle+u(r(-75,60))!)\bord0\shad0\blur1\1c&H7FD8FF&\fscx!u(r(35,85))!\fscy!u(r(35,85))!\frz!r(0,90)!\fad(0,250)\t(.7,\fscx0\fscy0\frz!r(-180,180)!)\p1}' + STAR), rnd=True)
add('光圈扩散', 'sing', 'shape', '缩放,模糊,淡入淡出',
    U, ('template syl noblank notext', 0, r'!retime("syl",0,0)!!retime("set",line.start_time,line.start_time+650)!'
     r'{\an7\pos($center,$middle)\1a&HFF&\3c&HFFC864&\bord!u(3)!\shad0\blur2\fscx!u(60)!\fscy!u(60)!\fad(40,400)\t(0,650,.5,\fscx!u(380)!\fscy!u(380)!\bord!u(.5)!)\p1}' + DOT))
add('爱心升起', 'sing', 'particle', '移动,旋转,淡入淡出',
    U, (fx(4), 2, r'!retime("syl",math.random(0,200),0)!!retime("set",line.start_time,line.start_time+math.random(800,1300))!'
     r'{\an7\move(!$center+u(r(-24,24))!,!$middle-u(r(0,20))!,!$center+u(r(-40,40))!,!$middle-u(r(70,110))!)\bord0\shad0\blur.6\1c&HA078FF&\fscx!u(r(18,36))!\fscy!u(r(18,36))!\frz!r(-15,15)!\fad(150,450)\t(\frz!r(-25,25)!)\p1}' + HEART), rnd=True)
add('音符飘起', 'sing', 'particle', '移动,旋转,淡入淡出',
    U, (fx(2), 2, r'!retime("syl",math.random(0,150),0)!!retime("set",line.start_time,line.start_time+math.random(800,1200))!'
     r'{\an7\move(!$center+u(r(-20,20))!,!$middle-u(r(20,30))!,!$center+u(r(-45,45))!,!$middle-u(r(80,115))!)\bord0\shad0\1c&HFFE0B0&\blur.5\fscx!u(r(38,60))!\fscy!u(r(38,60))!\frz!r(-20,20)!\fad(120,500)\t(0,400,\frz!r(-20,20)!)\t(400,900,\frz!r(-20,20)!)\p1}' + NOTE), rnd=True)
add('光柱', 'sing', 'shape', '缩放,模糊,淡入淡出',
    U, ('template syl noblank notext', 0, r'!retime("syl",0,350)!'
     r'{\an7\pos($center,$middle)\bord0\shad0\blur10\1c&HFFD08A&\1a&H50&\fscx!$width/30*100!\fscy!u(100)!\fad(80,350)\t(0,250,.5,\fscy!u(900)!)\t(!$dur*.5!,!$dur+350!,\fscx20)\p1}' + SQUARE))
add('樱瓣旋落', 'sing', 'particle', '移动,旋转,淡入淡出',
    U, (fx(5), 2, r'!retime("syl",math.random(0,200),0)!!retime("set",line.start_time,line.start_time+math.random(1200,2000))!'
     r'{\an7\move(!$center+u(r(-40,20))!,!$middle-u(r(20,50))!,!$center+u(r(20,110))!,!$middle+u(r(40,90))!)\bord0\shad0\1c&HCBB4FF&\blur.6\fscx!u(r(35,60))!\fscy!u(r(35,60))!\frz!r(0,360)!\fad(200,500)\t(\frz!r(-300,300)!\frx!r(100,400)!\fry!r(100,400)!)\p1}' + PETAL), rnd=True)
add('像素弹开', 'sing', 'particle', '移动,缩放,旋转',
    U, (fx(12), 2, r'!retime("syl",0,0)!!retime("set",line.start_time,line.start_time+math.random(350,650))!'
     r'{\an7\move(!$center+r(-.5,.5)*$width!,!$middle+u(r(-24,24))!,!$center+u(r(-70,70))!,!$middle+u(r(-70,70))!)\bord0\shad0\1c!({"&HFFC85A&","&H7A5CFF&","&H78E6B4&","&H50B4FF&"})[math.random(4)]!\fscx!u(r(30,75))!\fscy!u(r(30,75))!\t(.8,\fscx0\fscy0\frz!r(-180,180)!)\p1}' + SQUARE), rnd=True)
add('十字星闪', 'sing', 'shape', '缩放,旋转,发光',
    U, ('template syl noblank notext', 2, r'!retime("syl",0,0)!!retime("set",line.start_time,line.start_time+500)!'
     r'{\an7\pos(!$right-u(6)!,!$top+u(14)!)\bord0\shad0\blur1.5\1c&HFFFFFF&\fscx0\fscy0\t(0,170,.6,\fscx!u(90)!\fscy!u(90)!\frz25)\t(170,500,\fscx0\fscy0\frz60)\p1}' + STAR))
add('水波', 'sing', 'shape', '缩放,淡入淡出',
    U, ('template syl noblank notext loop 3', 0, r'!retime("syl",(j-1)*130,0)!!retime("set",line.start_time,line.start_time+700)!'
     r'{\an7\pos($center,!$bottom-u(8)!)\1a&HFF&\3c&HFFE6B4&\bord!u(1.5)!\shad0\blur1\fscx!u(20)!\fscy!u(6)!\fad(60,450)\t(0,700,.6,\fscx!u(300)!\fscy!u(75)!)\p1}' + DOT))

# ---------------------------------------------------------- disappearing, text
add('上升飘散', 'out', 'text', '移动,模糊,淡入淡出',
    (SYL, 0, out(r'\fad(0,400)\t(T0,T1,\blur10)', r'\move($center,$middle,!$center+u(8)!,!$middle-u(32)!,' + T0 + ',' + T1 + ')')))
add('缩小消失', 'out', 'text', '缩放,旋转',
    (SYL, 0, out(r'\t(T0,T1,1.6,\fscx0\fscy0\frz-40)')))
add('坠落', 'out', 'text', '移动,旋转,淡入淡出',
    (SYL, 0, out(r'\fad(0,300)\t(T0,T1,\frz!r(-45,45)!)', r'\move($center,$middle,!$center+u(r(-15,15))!,!$middle+u(r(60,90))!,' + T0 + ',' + T1 + ')')), rnd=True)
add('溶解', 'out', 'text', '模糊,淡入淡出',
    (SYL, 0, out(r'\fad(0,420)\t(T0,T1,1.4,\blur22\fscx115\fscy115)')))
add('横向拉断', 'out', 'text', '缩放,模糊,淡入淡出',
    (SYL, 0, out(r'\fad(0,260)\t(T0,T1,1.8,\fscx420\fscy6\blur5)')))
add('翻走', 'out', 'text', '旋转,淡入淡出',
    (SYL, 0, out(r'\fad(0,150)\t(T0,T1,1.6,\frx100)')))
add('切片滑散', 'out', 'text', '裁剪,移动,淡入淡出',
    (SYL + ' loop 4', 0, OUT + r'{\an5\move($center,$middle,!$center+(j%2==0 and 1 or -1)*u(45)!,$middle,' + T0 + ',' + T1 +
     r')\fad(0,300)\clip(0,!$top-u(20)+(j-1)*($height+u(40))/4!,20000,!$top-u(20)+j*($height+u(40))/4!)}'))

# ---------------------------------------------------------- disappearing, rest
END = r'!retime("postline",($si-1)*35+math.random(0,150),0)!!retime("set",line.start_time,line.start_time+math.random(700,1300))!'
add('灰烬', 'out', 'particle', '移动,模糊,淡入淡出',
    U, (fx(14), 1, END + r'{\an7\move(!$center+r(-.5,.5)*$width!,!$middle+u(r(-26,26))!,!$center+u(r(10,100))!,!$middle-u(r(20,90))!)\bord0\shad0\blur!r(.5,2)!\1c&HDCE6F0&\fscx!u(r(10,32))!\fscy!u(r(10,32))!\fad(60,500)\p1}' + DOT), rnd=True)
add('星尘坠落', 'out', 'particle', '移动,缩放,旋转',
    U, (fx(8), 1, END + r'{\an7\move(!$center+r(-.5,.5)*$width!,!$middle+u(r(-20,20))!,!$center+u(r(-40,40))!,!$middle+u(r(50,110))!)\bord0\shad0\blur1\1c&H96E1FF&\fscx!u(r(30,65))!\fscy!u(r(30,65))!\fad(60,400)\t(\fscx0\fscy0\frz!r(-180,180)!)\p1}' + STAR), rnd=True)

# ----------------------------------------------------------------- whole line
LINE = r'!retime("line",-300,300)!'
add('流光底线', 'line', 'shape', '裁剪,模糊,移动',
    U, ('template pre-line notext', 0, LINE + r'{\an7\pos($lcenter,!$lbottom+u(4)!)\bord0\shad0\1c&HFFC878&\blur1\fscx0\fscy!u(6)!\t(0,500,.5,\fscx!$lwidth/30*106!)\t(!$ldur+100!,!$ldur+600!,1.5,\fscx0)\p1}' + SQUARE),
    ('template pre-line notext', 1, LINE + r'{\an7\move(!$lleft-u(40)!,!$lbottom+u(4)!,!$lright+u(40)!,!$lbottom+u(4)!,200,!200+math.min($ldur,1800)!)\bord0\shad0\1c&HFFFFFF&\blur6\fscx!u(180)!\fscy!u(16)!\fad(300,300)\p1}' + DOT))
add('柔光底板', 'line', 'shape', '模糊,缩放,淡入淡出',
    U, ('template pre-line notext', 0, LINE + r'{\an7\pos($lcenter,$lmiddle)\bord0\shad0\1c&H201810&\1a&H60&\blur14\fscx!($lwidth+u(90))/30*100!\fscy0\fad(300,300)\t(0,350,.5,\fscy!($lheight+u(10))/30*100!)\p1}' + SQUARE))
add('漫天星点', 'line', 'particle', '移动,缩放,淡入淡出',
    U, (line(28), 0, r'!maxloop(math.ceil($ldur/120)+6)!!retime("line",math.random(-300,math.max(0,$ldur-600)),0)!!retime("set",line.start_time,line.start_time+math.random(700,1500))!'
     r'{\an7\pos(!$lleft+r(-.05,1.05)*$lwidth!,!$lmiddle+u(r(-60,60))!)\bord0\shad0\blur.8\1c&HFFF0D2&\fscx0\fscy0\t(0,350,\fscx!u(r(25,80))!\fscy!u(r(25,80))!)\t(350,1100,\fscx0\fscy0\frz60)\p1}' + STAR), rnd=True)
add('飘雪', 'line', 'particle', '移动,旋转,淡入淡出',
    U, (line(24), 0, r'!maxloop(math.ceil($ldur/160)+6)!!retime("line",math.random(-600,math.max(0,$ldur-900)),0)!!retime("set",line.start_time,line.start_time+math.random(1500,2300))!!set_x(r(-.08,1.08))!'
     r'{\an7\move(!$lleft+snow_x*$lwidth!,!$lmiddle-u(r(70,90))!,!$lleft+snow_x*$lwidth+u(r(-30,50))!,!$lmiddle+u(r(50,80))!)\bord0\shad0\blur.6\1c&HFFFFFF&\1a&H30&\fscx!u(r(16,40))!\fscy!u(r(16,40))!\fad(350,600)\t(\frz!r(-200,200)!)\p1}' + SNOW), rnd=True)
add('气泡上浮', 'line', 'particle', '移动,缩放,淡入淡出',
    U, (line(16), 0, r'!maxloop(math.ceil($ldur/250)+4)!!retime("line",math.random(-400,math.max(0,$ldur-900)),0)!!retime("set",line.start_time,line.start_time+math.random(1500,2400))!!set_x(r(-.03,1.03))!'
     r'{\an7\move(!$lleft+snow_x*$lwidth!,!$lbottom+u(r(5,20))!,!$lleft+snow_x*$lwidth+u(r(-20,20))!,!$ltop-u(r(10,50))!)\1a&HC0&\1c&HFFE6C8&\3c&HFFF0DC&\3a&H50&\bord!u(1.2)!\shad0\blur.6\fscx!u(r(20,70))!\fscy!u(r(20,70))!\fad(300,300)\p1}' + DOT), rnd=True)
add('呼吸辉光', 'line', 'text', '发光,模糊',
    U, ('template pre-line', 0, r'!retime("line",0,0)!{\an5\pos($lcenter,$lmiddle)\1a&HFF&\4a&HFF&\3c&HFFB464&\3a&H50&\bord!u(5)!\blur10\fad(300,300)\t(0,!$ldur*.25!,\bord!u(9)!)\t(!$ldur*.25!,!$ldur*.5!,\bord!u(5)!)\t(!$ldur*.5!,!$ldur*.75!,\bord!u(9)!)\t(!$ldur*.75!,$ldur,\bord!u(5)!)}'),
    (SYL, 1, r'!retime("line",0,0)!' + P + r'\fad(300,300)}'))
add('双色渐变', 'line', 'text', '渐变,淡入淡出',
    (SYL, 1, r'!retime("line",0,0)!' + P + r'\1vc(&HFFFFFF&,&HFFFFFF&,&HFFB45A&,&HFFB45A&)\fad(250,250)}'), mod=True)

# ------------------------------------------------------------ complete effects
RECIPES = {}
def combine(title, tags, *names):
    rows, mod, rnd = [], False, False
    for n in names:
        e = next(e for e in E if e[0] == n)
        rows += [r for r in e[6] if r not in rows]; mod |= e[4]; rnd |= e[5]
    RECIPES[title] = names
    add(title, 'whole', 'particle', tags, *rows, mod=mod, rnd=rnd)
combine('整套 · 清新', '移动,模糊,淡入淡出', '轻落', '亮起回落', '光圈扩散', '上升飘散')
combine('整套 · 星夜', '移动,缩放,发光', '烟雾凝聚', '星点汇聚', '辉光脉冲', '十字星闪', '溶解', '灰烬')
combine('整套 · 热血', '缩放,抖动', '弹出', '重击', '星火迸发', '横向拉断')
combine('整套 · 恋歌', '移动,旋转,淡入淡出', '翻牌', '轻跳', '爱心升起', '樱瓣旋落', '上升飘散')
combine('整套 · 冬日', '移动,模糊,淡入淡出', '光尘飘入', '轻落', '描边呼吸', '飘雪', '溶解')
combine('整套 · 电子', '频闪,移动,缩放', '霓虹点亮', '扫光填色', '像素弹开', '切片滑散')

# ------------------------------------------------------------ more pieces
# They are here because every effect keeps its number forever, files refer to it
add('淡入', 'in', 'text', '淡入淡出', (SYL, 0, '!retime("start2syl",-250,0)!' + P + r'\fad(250,0)}'))
add('左侧滑入', 'in', 'text', '移动,淡入淡出',
    (SYL, 0, IN + r'{\an5\move(!$center-u(90)!,$middle,$center,$middle,0,360)\fad(220,0)\blur3\t(200,360,\blur0)}'))
add('高处落下', 'in', 'text', '移动,缩放,淡入淡出',
    (SYL, 0, IN + r'{\an5\move($center,!$middle-u(85)!,$center,$middle,0,270)\fad(120,0)\fscy125\t(260,330,\fscx114\fscy82)\t(330,420,\fscx100\fscy100)}'))
add('放大落定', 'in', 'text', '缩放,模糊,淡入淡出',
    (SYL, 0, IN + P + r'\fad(200,0)\fscx260\fscy260\blur6\t(0,300,.5,\fscx94\fscy94\blur0)\t(300,400,\fscx100\fscy100)}'))
add('旋转登场', 'in', 'text', '旋转,缩放,淡入淡出',
    (SYL, 0, IN + P + r'\fad(160,0)\fscx40\fscy40\frz200\t(0,420,.5,\fscx100\fscy100\frz0)}'))
add('波浪涌入', 'in', 'text', '移动,淡入淡出',
    (SYL, 0, IN + r'{\an5\move($center,!$middle+($si%2==0 and -1 or 1)*u(42)!,$center,$middle,0,420)\fad(260,0)}'))
add('唱到变大', 'sing', 'text', '缩放,变色', (SYL, 1, SING + P + r'\1c&H5AD2FF&\fscx100\fscy100\t(0,!math.min(160,$dur*.4)!,.6,\fscx138\fscy138)'
    r'\t(!$dur*.5!,$dur,\fscx100\fscy100\1c!line.styleref.color1!)}'))
add('左右摇摆', 'sing', 'text', '旋转',
    (SYL, 1, SING + P + r'\t(0,!$dur*.2!,\frz12)\t(!$dur*.2!,!$dur*.5!,\frz-10)\t(!$dur*.5!,!$dur*.75!,\frz5)\t(!$dur*.75!,$dur,\frz0)}'))
add('彩虹闪过', 'sing', 'text', '变色',
    (SYL, 1, SING + P + r'\t(0,!$dur*.2!,\1c&H6A6AFF&)\t(!$dur*.2!,!$dur*.4!,\1c&H4AD8FF&)\t(!$dur*.4!,!$dur*.6!,\1c&H7BE08A&)\t(!$dur*.6!,!$dur*.8!,\1c&HFFB060&)\t(!$dur*.8!,$dur,\1c!line.styleref.color1!)}'))
add('心跳', 'sing', 'text', '缩放',
    (SYL, 1, SING + P + r'\t(0,!$dur*.15!,\fscx122\fscy122)\t(!$dur*.15!,!$dur*.35!,\fscx100\fscy100)\t(!$dur*.35!,!$dur*.5!,\fscx114\fscy114)\t(!$dur*.5!,!$dur*.8!,\fscx100\fscy100)}'))
add('光斑掠过', 'sing', 'text', '裁剪,发光',
    (SYL, 1, SING + P + '}'),
    (SYL, 2, SING + P + r'\1c&HFFFFFF&\3c&HFFFFFF&\bord!u(1.5)!\shad0\blur3\clip(!$left-u(22)!,0,!$left-u(6)!,20000)\t(0,$dur,\clip(!$right+u(6)!,0,!$right+u(22)!,20000))}'))
add('淡出', 'out', 'text', '淡入淡出', (SYL, 0, '!retime("syl2end",0,250)!' + P + r'\fad(0,250)}'))
add('右侧滑走', 'out', 'text', '移动,淡入淡出',
    (SYL, 0, out(r'\fad(0,300)\t(T0,T1,\blur4)', r'\move($center,$middle,!$center+u(90)!,$middle,' + T0 + ',' + T1 + ')')))
add('放大散开', 'out', 'text', '缩放,模糊,淡入淡出',
    (SYL, 0, out(r'\fad(0,360)\t(T0,T1,.7,\fscx210\fscy210\blur8)')))
add('旋转离开', 'out', 'text', '旋转,缩放,淡入淡出',
    (SYL, 0, out(r'\fad(0,260)\t(T0,T1,1.4,\frz-180\fscx30\fscy30)')))
add('跳一下再落', 'out', 'text', '移动,淡入淡出',
    (SYL, 0, out(r'\org(!$center-10000!,$middle)\fad(0,200)\t(T0,!$ldur-$end+($si-1)*35+150!,.6,\frz!u(20)*.00573!)\t(!$ldur-$end+($si-1)*35+150!,T1,1.6,\frz!-u(60)*.00573!)')))
add('整行光晕', 'line', 'text', '发光,模糊,淡入淡出',
    U, ('template pre-line', 0, '!retime("line",-200,200)!' + r'{\an5\pos($lcenter,$lmiddle)\1a&HFF&\4a&HFF&\3c&HFFA05A&\3a&H40&\bord!u(6)!\blur12\fad(250,250)}'))
add('彩虹光晕', 'line', 'text', '发光,变色,模糊',
    U, ('template pre-line', 0, '!retime("line",-200,200)!' + r'{\an5\pos($lcenter,$lmiddle)\1a&HFF&\4a&HFF&\3c&H7A7AFF&\3a&H40&\bord!u(5)!\blur10\fad(250,250)\t(0,!$ldur*.25!,\3c&H5AD8FF&)\t(!$ldur*.25!,!$ldur*.5!,\3c&H8CE69A&)\t(!$ldur*.5!,!$ldur*.75!,\3c&HFFB45A&)\t(!$ldur*.75!,$ldur,\3c&HE07AFF&)}'))
add('扫过的光', 'line', 'text', '裁剪,发光',
    U, ('template pre-line', 5, '!retime("line",0,0)!' + r'{\an5\pos($lcenter,$lmiddle)\1c&HFFFFFF&\3c&HFFFFFF&\3a&H60&\4a&HFF&\bord!u(1)!\blur2\clip(!$lleft-u(70)!,0,!$lleft-u(30)!,20000)\t(!$ldur*.15!,!math.min($ldur*.85,$ldur*.15+1600)!,\clip(!$lright+u(30)!,0,!$lright+u(70)!,20000))}'))
add('书名框', 'line', 'shape', '移动,淡入淡出',
    U, ('template pre-line notext', 0, '!retime("line",-250,250)!' + r'{\an7\move(!$lleft+u(10)!,$lmiddle,!$lleft-u(26)!,$lmiddle,0,350)\bord0\shad0\1c&HFFFFFF&\fad(250,250)\fscx!u(100)!\fscy!u(100)!\p1}m 0 -38 l 14 -38 l 14 -33 l 5 -33 l 5 33 l 14 33 l 14 38 l 0 38'),
    ('template pre-line notext', 0, '!retime("line",-250,250)!' + r'{\an7\move(!$lright-u(10)!,$lmiddle,!$lright+u(26)!,$lmiddle,0,350)\bord0\shad0\1c&HFFFFFF&\fad(250,250)\fscx!u(100)!\fscy!u(100)!\p1}m 0 -38 l -14 -38 l -14 -33 l -5 -33 l -5 33 l -14 33 l -14 38 l 0 38'))
add('上下双线', 'line', 'shape', '缩放,淡入淡出',
    U, ('template pre-line notext', 0, '!retime("line",-250,250)!' + r'{\an7\pos($lcenter,!$ltop-u(5)!)\bord0\shad0\1c&HFFE0B4&\fad(200,250)\fscx0\fscy!u(7)!\t(0,400,.5,\fscx!($lwidth+u(40))/30*100!)\p1}' + SQUARE),
    ('template pre-line notext', 0, '!retime("line",-250,250)!' + r'{\an7\pos($lcenter,!$lbottom+u(5)!)\bord0\shad0\1c&HFFE0B4&\fad(200,250)\fscx0\fscy!u(7)!\t(0,400,.5,\fscx!($lwidth+u(40))/30*100!)\p1}' + SQUARE))
add('彩色底条', 'line', 'shape', '缩放,淡入淡出',
    U, ('template pre-line notext', 0, '!retime("line",-250,250)!' + r'{\an7\move(!$lleft-u(20)!,$lmiddle,$lcenter,$lmiddle,0,350)\bord0\shad0\1c&HC8643C&\1a&H50&\blur1\fad(150,250)\fscx0\fscy!$lheight/30*100!\t(0,350,.5,\fscx!($lwidth+u(44))/30*100!)\p1}' + SQUARE))
add('彩纸飞舞', 'sing', 'particle', '移动,旋转,变色',
    U, (fx(7), 2, r'!retime("syl",0,0)!!retime("set",line.start_time,line.start_time+math.random(900,1500))!'
     r'{\an7\move(!$center+u(r(-14,14))!,!$top+u(r(-6,10))!,!$center+u(r(-90,90))!,!$middle+u(r(40,100))!)\bord0\shad0\1c!({"&H5A7AFF&","&H50D2FF&","&H8CE06E&","&HFFB45A&","&HE678DC&"})[math.random(5)]!\fscx!u(r(20,45))!\fscy!u(r(35,60))!\frz!r(0,360)!\fad(60,400)\t(\frx!r(200,700)!\fry!r(200,700)!\frz!r(-200,200)!)\p1}' + SQUARE), rnd=True)
add('萤火虫', 'line', 'particle', '移动,发光,淡入淡出',
    U, (line(14), 2, r'!maxloop(math.ceil($ldur/300)+4)!!retime("line",math.random(-300,math.max(0,$ldur-900)),0)!!retime("set",line.start_time,line.start_time+math.random(1400,2200))!!set_x(r(-.03,1.03))!'
     r'{\an7\move(!$lleft+snow_x*$lwidth!,!$lmiddle+u(r(-50,50))!,!$lleft+snow_x*$lwidth+u(r(-60,60))!,!$lmiddle+u(r(-60,60))!)\bord!u(2)!\3c&H50E6FF&\3a&H60&\shad0\blur4\1c&HC8FFFF&\fscx!u(r(10,22))!\fscy!u(r(10,22))!\fad(450,500)\p1}' + DOT), rnd=True)
add('小流星', 'sing', 'shape', '移动,发光,淡入淡出',
    U, ('template syl noblank notext', 2, r'!retime("syl",-60,0)!!retime("set",line.start_time,line.start_time+520)!'
     r'{\an7\move(!$center+u(120)!,!$middle-u(110)!,!$center-u(40)!,!$middle+u(20)!)\bord0\shad0\blur2\1c&HFFF0C8&\frz-42\fad(80,260)\fscx!u(110)!\fscy!u(110)!\p1}m -4 0 b -4 -4 2 -4 60 0 b 2 4 -4 4 -4 0'))
add('入场光圈', 'in', 'particle', '缩放,旋转,淡入淡出',
    U, (fx(6), 1, r'!retime("start2syl",-450+math.min(($si-1)*40,$start),0)!!retime("set",line.start_time+150,line.start_time+650)!'
     r'{\an7\move($center,$middle,!$center+u(58)*math.cos(j*math.pi/3)!,!$middle+u(58)*math.sin(j*math.pi/3)!)\bord0\shad0\blur.8\1c&HA0E6FF&\fscx!u(45)!\fscy!u(45)!\fad(60,260)\t(\fscx!u(10)!\fscy!u(10)!)\p1}' + DOT))
add('泡泡破裂', 'out', 'particle', '缩放,淡入淡出',
    U, (fx(5), 1, END + r'{\an7\pos(!$center+r(-.5,.5)*$width!,!$middle+u(r(-30,26))!)\1a&HFF&\3c&HFFF0DC&\bord!u(1.4)!\shad0\blur.5\fscx!u(r(10,25))!\fscy!u(r(10,25))!\fad(60,300)\t(0,600,.5,\fscx!u(r(60,130))!\fscy!u(r(60,130))!)\p1}' + DOT), rnd=True)

# Nothing is there at all. Without them the plain text is shown wherever no piece is.
add('唱到才出现', 'in', 'text', '', ('code once', 0, 'hidden = true'))
add('唱到时藏起来', 'sing', 'text', '', ('code once', 0, 'hidden = true'))
add('唱完就消失', 'out', 'text', '', ('code once', 0, 'hidden = true'))

add('敲出来', 'sing', 'text', '淡入淡出', (SYL, 0, SING + P + r'\fad(50,0)}'))
KTV = ('template line', 0, r'!retime("set",$lstart-250,$lend+250)!{\1c&HFF9E3C&!$si>1 and "" or "\\an5\\pos($lcenter,$lmiddle)\\fad(250,250)\\2c"..line.styleref.color1.."\\k25"!\kf$kdur}')
add('KTV 变色', 'line', 'text', '变色', KTV)

# ------------------------------------------------------------ one click effects of the simple view
# Every one of them has text for the entrance, for the time while it's sung and for the end
WHOLE = '!retime("line",-250,250)!'
LP = r'{\an5\pos($lcenter,$lmiddle)'
PARTS = {
    '淡入': [(SYL, 0, '!retime("start2syl",-250,0)!' + P + r'\fad(250,0)}')],
    '淡出': [(SYL, 0, '!retime("syl2end",0,250)!' + P + r'\fad(0,250)}')],
    '变大': [(SYL, 1, SING + P + r'\1c&H5AD2FF&\fscx100\fscy100\t(0,!math.min(160,$dur*.4)!,.6,\fscx138\fscy138)'
             r'\t(!$dur*.5!,$dur,\fscx100\fscy100\1c!line.styleref.color1!)}')],
}
def preset(group, title, tags, *names, rows=()):
    rows, rnd = list(rows), False
    RECIPES[title] = names
    for n in names:
        if n in PARTS:
            rows += PARTS[n]
            continue
        e = next(e for e in E if e[0] == n)
        rows += [r for r in e[6] if r not in rows]; rnd |= e[5]
    add(title, 'whole', 'particle', tags, *rows, rnd=rnd, group=group)

preset('常用', '淡入淡出', '淡入淡出', rows=[('template pre-line', 0, WHOLE + LP + r'\fad(250,250)}')])
# In one row, because rows which belong together by name are mixed up when two styles use them
preset('常用', 'KTV 变色', '变色', rows=[KTV])
preset('常用', '打字机', '淡入淡出', rows=[(SYL, 0, '!retime("set",$lstart+$start,$lend+250)!' + P + r'\fad(50,250)}')])
# Made of other pieces they look the same
RECIPES.update({'淡入淡出': ('淡入', '淡出'), 'KTV 变色': ('KTV 变色',), '打字机': ('唱到才出现', '敲出来', '淡出')})
preset('常用', '唱到就变大', '缩放,变色', '淡入', '变大', '淡出')
preset('常用', '唱到就亮起', '变色', '淡入', '亮起回落', '淡出')
preset('温柔', '轻轻飘落', '移动,模糊', '轻落', '轻跳', '上升飘散')
preset('温柔', '烟雾聚散', '模糊,发光', '烟雾凝聚', '辉光脉冲', '溶解')
preset('温柔', '阳光微尘', '移动,发光', '光尘飘入', '轻落', '描边呼吸', '溶解')
preset('温柔', '水波荡开', '缩放', '上下拼合', '亮起回落', '水波', '溶解')
preset('温柔', '清新光圈', '移动,模糊', '轻落', '亮起回落', '光圈扩散', '上升飘散')
preset('可爱', '果冻弹弹', '缩放,变形', '弹出', '果冻', '缩小消失')
preset('可爱', '爱心冒泡', '移动,缩放', '弹出', '轻跳', '爱心升起', '缩小消失')
preset('可爱', '音符跳舞', '移动', '轻落', '轻跳', '音符飘起', '上升飘散')
preset('可爱', '咕嘟气泡', '移动,缩放', '弹出', '果冻', '气泡上浮', '缩小消失')
preset('可爱', '翻转卡片', '旋转', '翻牌', '转体', '翻走')
preset('热血', '重拳出击', '缩放,抖动', '拉伸入场', '重击', '横向拉断')
preset('热血', '火花四溅', '移动,抖动', '四面归位', '重击', '星火迸发', '坠落')
preset('热血', '霓虹灯牌', '频闪,发光', '霓虹点亮', '辉光脉冲', '溶解')
preset('热血', '像素风暴', '移动,裁剪', '拉伸入场', '扫光填色', '像素弹开', '切片滑散')
preset('热血', '重重残影', '缩放', '拉伸入场', '残影扩散', '切片滑散')
preset('热血', '光柱登场', '缩放,发光', '卷帘升起', '亮起回落', '光柱', '横向拉断')
preset('梦幻', '满天繁星', '移动,发光', '烟雾凝聚', '辉光脉冲', '漫天星点', '溶解')
preset('梦幻', '樱花飘落', '移动,旋转', '轻落', '轻跳', '樱瓣旋落', '上升飘散')
preset('梦幻', '下雪天', '移动,模糊', '轻落', '描边呼吸', '飘雪', '溶解')
preset('梦幻', '十字星光', '缩放,发光', '烟雾凝聚', '亮起回落', '十字星闪', '溶解')
preset('梦幻', '化成灰烬', '移动,模糊', '烟雾凝聚', '辉光脉冲', '溶解', '灰烬')
preset('梦幻', '流光底线', '裁剪,变色', '卷帘升起', '扫光填色', '流光底线', '溶解')
preset('梦幻', '星尘坠落', '移动,缩放', '弹出', '亮起回落', '星尘坠落', '缩小消失')

# ------------------------------------------------------------ pieces which follow the music
# The program writes the times of the beats (milliseconds) into the first row when
# the piece is used. Without them there is one every half a second.
BEATS = ('code once', 0, 'fxbeats = {}')
# beats(): beats while the line is shown, as {time since its start, number}
# pulse(f, up, down): codes for every beat, f(number) gives the look on the beat and the one after it
# onbeat(n, ms): show the line from the nth beat on
ONBEAT = ('code once', 0,
    'function beats() local a, b, t = line.start_time, line.end_time, {} '
    'if #fxbeats > 1 then for k = 1, #fxbeats do if fxbeats[k] >= a and fxbeats[k] < b then t[#t + 1] = {fxbeats[k] - a, k} end end '
    'else for k = 0, math.floor((b - orgline.start_time) / 500) do if orgline.start_time + k * 500 >= a then t[#t + 1] = {orgline.start_time + k * 500 - a, k + 1} end end end return t end; '
    'function pulse(f, up, down) local s, t = "", beats() for i = 1, #t do local x, on, off = t[i][1], f(t[i][2]) '
    'local d = math.min(down, (t[i + 1] and t[i + 1][1] - x or 9999) - up) '
    's = s .. string.format("\\\\t(%d,%d,%s)", math.max(0, x - up), math.max(1, x), on) '
    'if off and d > 0 then s = s .. string.format("\\\\t(%d,%d,%s)", math.max(1, x), x + d, off) end end return s end; '
    'function onbeat(n, ms) local t = beats()[n] if t then retime("set", line.start_time + t[1], line.start_time + t[1] + ms) else retime("set", line.start_time, line.start_time) end return "" end')
LINE0 = '!retime("line",0,0)!'
BIG = r'pulse(function() return "\\fscx112\\fscy112", "\\fscx100\\fscy100" end,60,280)'
add('跟拍放大', 'line', 'text', '节拍,缩放',
    ('template pre-line', 1, LINE0 + LP + r'\fad(250,250)!' + BIG + '!}'))
add('跟拍跳动', 'line', 'text', '节拍,移动',
    (SYL, 1, LINE0 + P + r'\fad(250,250)\org(!$center-10000!,$middle)!pulse(function(k) return (k+$si)%2==0 and "\\frz"..u(15)*.00573 or "\\frz0", "\\frz0" end,80,240)!}'))
add('跟拍换色', 'line', 'text', '节拍,变色',
    (SYL, 1, LINE0 + P + r'\fad(250,250)!pulse(function(k) return "\\1c"..({"&H7A8CFF&","&H6ADCFF&","&H96E88C&","&HFFC46E&","&HF08CDC&"})[(k+$si)%5+1] end,40,0)!}'))
add('跟拍摇摆', 'line', 'text', '节拍,旋转',
    ('template pre-line', 1, LINE0 + LP + r'\fad(250,250)!pulse(function(k) return k%2==0 and "\\frz2.4" or "\\frz-2.4" end,220,0)!}'))
add('跟拍 KTV', 'line', 'text', '节拍,变色,缩放',
    ('template line', 0, r'!retime("set",$lstart-250,$lend+250)!{\1c&HFF9E3C&!$si>1 and "" or "\\an5\\pos($lcenter,$lmiddle)\\fad(250,250)\\2c"..line.styleref.color1.."\\k25"..' + BIG.replace('112', '109') + r'!\kf$kdur}'))
add('跟拍闪光', 'line', 'text', '节拍,发光',
    ('template pre-line', 0, LINE0 + LP + r'\1a&HFF&\4a&HFF&\3c&HFFB45A&\3a&HFF&\bord!u(4)!\blur9!pulse(function() return "\\3a&H18&\\bord"..u(8), "\\3a&HFF&\\bord"..u(4) end,50,330)!}'))
add('跟拍重影', 'line', 'text', '节拍,移动',
    ('template pre-line loop 2', 0, LINE0 + r'{\an5\pos(!$lcenter+(j*2-3)*u(9)!,$lmiddle)\bord0\shad0\1c!j==1 and "&H5A46FF&" or "&HFFE646&"!\1a&HFF&!pulse(function() return "\\1a&H60&", "\\1a&HFF&" end,30,260)!}'))
add('跟拍光圈', 'line', 'shape', '节拍,缩放',
    ('template pre-line notext loop 60', 0, LINE0 + r'!maxloop(math.max(1,#beats()))!!onbeat(j,620)!'
     r'{\an7\pos($lcenter,$lmiddle)\1a&HFF&\3c&HFFC864&\bord!u(2.6)!\shad0\blur2\fscx!$lwidth/40*70!\fscy!u(90)!\fad(20,380)\t(0,620,.5,\fscx!($lwidth+u(170))/40*100!\fscy!u(330)!\bord!u(.6)!)\p1}' + DOT))
add('跟拍星星', 'line', 'particle', '节拍,移动',
    ('template pre-line notext loop 240', 0, LINE0 + r'!maxloop(math.max(1,#beats())*5)!!onbeat(math.ceil(j/5),math.random(450,800))!!set_x(r(-.02,1.02))!'
     r'{\an7\move(!$lleft+snow_x*$lwidth!,!$lmiddle+u(r(-16,10))!,!$lleft+snow_x*$lwidth+u(r(-34,34))!,!$lmiddle-u(r(36,78))!)\bord0\shad0\blur.8\1c&H7FD8FF&\fscx!u(r(40,85))!\fscy!u(r(40,85))!\frz!r(0,90)!\fad(0,260)\t(.7,\fscx0\fscy0\frz!r(-160,160)!)\p1}' + STAR), rnd=True)
add('节奏条', 'line', 'shape', '节拍,缩放',
    ('template pre-line notext loop 32', 0, LINE0 + r'{\an7\pos(!$lleft+(j-.5)/32*$lwidth!,!$ltop+u(4)!)\bord0\shad0\1c&HFFC878&\1a&H28&\blur.5\fad(250,250)\fscx!$lwidth/32*6.2!\fscy!u(6)!'
     r'!pulse(function() return "\\fscy"..u(r(18,64)*(.45+.55*math.sin(math.pi*(j-.5)/32))), "\\fscy"..u(6) end,70,380)!\p1}m -5 0 l 5 0 l 5 -100 l -5 -100'), rnd=True)
preset('节拍', '跟着节拍唱', '节拍,变色,缩放', rows=[E[-6][6][0]])
RECIPES['跟着节拍唱'] = ('跟拍 KTV',)
preset('节拍', '星星点点', '节拍,移动', '跟拍跳动', '跟拍星星')
preset('节拍', '音乐节奏条', '节拍,变色', '淡入', '亮起回落', '淡出', '节奏条')
preset('节拍', '舞台灯光', '节拍,发光', '淡入', '变大', '淡出', '跟拍闪光', '跟拍光圈')
preset('节拍', '迪斯科', '节拍,变色', '跟拍换色', '跟拍重影', '跟拍闪光')
preset('节拍', '左右摇摆', '节拍,旋转', '跟拍摇摆', '跟拍光圈')

X = ('code once', 0, 'function set_x(x) snow_x = x return "" end')
target = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../automation/fxstudio/originals.txt')
with open(target, 'w', encoding='utf-8', newline='\n') as f:
    ids, names = [], {}
    SAME = {'变大': '唱到变大'}
    for title, phase, kind, tags, mod, rnd, rows, group in E:
        ids.append(('p%d' if group else 'n%d') % (1 + sum(i[0] == ('p' if group else 'n') for i in ids)))
        rows = list(rows)
        if any('u(' in r[2] for r in rows if not r[0].startswith('code')) or any('!r(' in r[2] for r in rows):
            rows = [U] + [r for r in rows if r != U]
        if any('set_x' in r[2] for r in rows): rows.insert(0, X)
        if any('beat' in r[2] or 'pulse(' in r[2] for r in rows): rows = [BEATS, ONBEAT] + rows
        f.write('T\t%s\t%s\t\t\n' % (title, group or '原创'))
        for n, (effect, layer, text) in enumerate(rows, 1):
            word, _, rest = effect.partition(' ')
            f.write('R\t%d\t%s\t%d\t%s\t%s\n' % (n, word, layer, effect, text))
        f.write('P\t%s\t%s\t%s\t%s\t%s%s\t\t1\t1\t1\t*' % (ids[-1], phase, kind, tags, 'm' * mod, 'r' * rnd))
        # The places are written by judge.py
        if phase == 'whole' and RECIPES[title]: f.write('\t\t' + '+'.join(names[SAME.get(n, n)] for n in RECIPES[title]))
        f.write('\n')
        names[title] = ids[-1]
print(len(E), 'effects')
if len(sys.argv) > 1:
    pictures.write(target[:-4] + '.bin', sys.argv[1], ids)
