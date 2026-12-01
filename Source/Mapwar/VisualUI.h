#pragma once
#include "CoreMinimal.h"
#include "MenuUI.h"

class UCanvas;
class UFont;
namespace visualui {
void glyph(UCanvas* Canvas,menu::Rect Area,menu::Glyph Glyph,FLinearColor Color,float Scale,float X,float Y);
void weapon(UCanvas* Canvas,menu::Rect Area,int Slot,int Variant,float Scale,float X,float Y);
void surface(UCanvas* Canvas,menu::Rect Area,menu::SurfaceKind Kind,FLinearColor Accent,float Radius,float Scale,float X,float Y);
void frame(UCanvas* Canvas,menu::Rect Area,FLinearColor Color,bool Brackets,float Scale,float X,float Y);
void progressBar(UCanvas* Canvas,menu::Rect Area,float Amount,FLinearColor Color,int Steps,float Scale,float X,float Y);
void backdrop(UCanvas* Canvas,float ClipW,float ClipH,float Scale,float X,float Y,double Seconds);
void heroScrim(UCanvas* Canvas,float ClipW,float ClipH,float Scale,float X,float Y,float Darkness);
void centeredText(UCanvas* Canvas,UFont* Font,menu::Rect Area,const char* Text,float Size,FLinearColor Color,bool Shadow,float Scale,float X,float Y);
}
