#pragma once
#include "CoreMinimal.h"
#include "MenuUI.h"

class UCanvas;
namespace visualui {
void glyph(UCanvas* Canvas,menu::Rect Area,menu::Glyph Glyph,FLinearColor Color,float Scale,float X,float Y);
void weapon(UCanvas* Canvas,menu::Rect Area,int Slot,int Variant,float Scale,float X,float Y);
}
