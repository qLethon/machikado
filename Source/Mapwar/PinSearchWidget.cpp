#include "PinSearchWidget.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/CompositeFont.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SViewport.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Text/STextBlock.h"

namespace {
// Theme 02: Pop Street Map Search Bar (#FFFDF5 Cream + #14121F Thick Outline + #FF2E93 Pink & #C8FF00 Lime)
const FLinearColor SearchPanel(FColor(255,253,245,255)), SearchText(FColor(20,18,31,255)), SearchAccent(FColor(255,46,147,255));
const FLinearColor ControlFill(FColor(242,238,224,255)), HoverFill(FColor(200,255,0,255));
const FLinearColor SearchBorder(FColor(20,18,31,255));
const FLinearColor SearchWarning(FColor(255,107,0,255));

bool HideSearchText() {
    static const bool hide=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
    return hide;
}
FLinearColor SearchTextColor(FLinearColor normal) {
    return HideSearchText() ? FLinearColor::Transparent : normal;
}

class SSearchEntry : public SEditableTextBox {
public:
    void Construct(const FArguments& Args) {
        SEditableTextBox::Construct(Args);
        if (HideSearchText()) {
            EditableText->SetColorAndOpacity(FLinearColor::Transparent);
            // Slate paints hints with their own alpha, independently of the entry's text style.
            EditableText->SetHintTextOpacity(0.f);
        }
    }
};

enum class ESearchMark { Search, Clear, Pin, Next, Empty, Invalid, Disconnected };

class SSearchMark : public SLeafWidget {
public:
    SLATE_BEGIN_ARGS(SSearchMark) : _Mark(ESearchMark::Search), _Color(SearchAccent) {}
        SLATE_ARGUMENT(ESearchMark,Mark)
        SLATE_ARGUMENT(FLinearColor,Color)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args) {
        Mark=Args._Mark;
        Color=Args._Color;
        SetVisibility(EVisibility::HitTestInvisible);
    }
    FVector2D ComputeDesiredSize(float) const override { return {23,23}; }
    int32 OnPaint(const FPaintArgs&,const FGeometry& Space,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 Layer,const FWidgetStyle& Style,bool) const override {
        const FVector2f size(Space.GetLocalSize());
        const float scale=FMath::Min(size.X,size.Y)/24.f;
        const FVector2f origin=(size-FVector2f(24,24)*scale)*.5f;
        const auto line=[&](TArray<FVector2f> points) {
            for (auto& p:points) p=origin+scale*p;
            FSlateDrawElement::MakeLines(Out,Layer,Space.ToPaintGeometry(),MoveTemp(points),ESlateDrawEffect::None,
                                          Color*Style.GetColorAndOpacityTint(),true,2.f*scale);
        };
        const auto ring=[&](FVector2f center,float radius) {
            TArray<FVector2f> points;
            for (int i=0;i<=20;++i) {
                const float angle=2.f*PI*i/20.f;
                points.Add(center+radius*FVector2f(FMath::Cos(angle),FMath::Sin(angle)));
            }
            line(MoveTemp(points));
        };
        switch (Mark) {
            case ESearchMark::Search:
            case ESearchMark::Empty:
                ring({10,10},6.2f);
                line({{14.5f,14.5f},{21,21}});
                if (Mark==ESearchMark::Empty) line({{7,10},{13,10}});
                break;
            case ESearchMark::Clear: line({{6,6},{18,18}}); line({{18,6},{6,18}}); break;
            case ESearchMark::Pin:
                line({{12,22},{6,14},{4.8f,9},{6,5},{9,3},{15,3},{18,5},{19.2f,9},{18,14},{12,22}});
                ring({12,9},2.5f);
                break;
            case ESearchMark::Next: line({{9,5},{16,12},{9,19}}); break;
            case ESearchMark::Invalid:
                line({{9,4},{16,19},{2,19},{9,4}});
                line({{9,9},{9,13}}); line({{9,15},{9,16}});
                line({{17,5},{22,5}}); line({{19.5f,5},{19.5f,15}}); line({{17,15},{22,15}});
                break;
            case ESearchMark::Disconnected:
                // Broken wireless signal at the top, a clockwise retry arrow underneath.
                line({{2,7},{5,4},{9,3},{12,3}});
                line({{16,4},{19,7}});
                line({{5,10},{8,8},{10,8}}); line({{16,1},{8,14}});
                line({{22,15},{20,12},{17,11},{14,12},{12,15},{12,18},{14,21},{18,22},{21,20}});
                line({{22,10},{22,15},{17,15}});
                break;
        }
        return Layer;
    }
private:
    ESearchMark Mark;
    FLinearColor Color;
};

FSlateFontInfo PlaceFont() {
    const FString Fonts=FPaths::EngineContentDir() / TEXT("Slate/Fonts");
    auto Family=MakeShared<FCompositeFont>(TEXT("Regular"),Fonts / TEXT("Roboto-Regular.ttf"),
        EFontHinting::Default,EFontLoadingPolicy::LazyLoad);
    // Place names can contain characters outside the HUD's subset, also in an English game locale.
    Family->FallbackTypeface.Typeface.Fonts.Emplace(TEXT("Regular"),Fonts / TEXT("DroidSansFallback.ttf"),
        EFontHinting::Default,EFontLoadingPolicy::LazyLoad);
    return FSlateFontInfo(Family,15,TEXT("Regular"));
}
}

void SPinSearchWidget::Construct(const FArguments& Args) {
    OnPlacePicked=Args._OnPlacePicked;
    OnSearchFeedback=Args._OnSearchFeedback;
    Font=PlaceFont();
    EntryStyle=FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
    EntryStyle.SetBackgroundImageNormal(FSlateRoundedBoxBrush(ControlFill,9.f,SearchBorder,2.f))
        .SetBackgroundImageHovered(FSlateRoundedBoxBrush(SearchPanel,9.f,SearchAccent,2.2f))
        .SetBackgroundImageFocused(FSlateRoundedBoxBrush(SearchPanel,9.f,SearchAccent,2.5f))
        .SetBackgroundColor(FLinearColor::White);
    ButtonStyle=FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
    ButtonStyle.SetNormal(FSlateRoundedBoxBrush(ControlFill,9.f,SearchBorder,2.f))
        .SetHovered(FSlateRoundedBoxBrush(HoverFill,9.f,SearchBorder,2.2f))
        .SetPressed(FSlateRoundedBoxBrush(SearchPanel,9.f,SearchAccent,2.2f));
    SetVisibility(EVisibility::SelfHitTestInvisible);
    static const FSlateRoundedBoxBrush PanelBrush(SearchPanel,12.f,SearchBorder,2.8f);
    auto Controls=SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight()[
            SNew(SBox).HeightOverride(44)[
                SNew(SBorder).BorderImage(&PanelBrush).Padding(4)[
                    SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().FillWidth(1)[
                        SAssignNew(Entry,SSearchEntry)
                        .Style(&EntryStyle).Font(Font).ForegroundColor(SearchText).FocusedForegroundColor(SearchText)
                        .Padding(FMargin(9,2))
                        .HintText(FText::FromString(TEXT("地名・住所・緯度経度")))
                        .ClearKeyboardFocusOnCommit(false)
                        .OnTextChanged_Lambda([this](const FText&) {
                            Search.Cancel();
                            Refresh();
                        })
                        .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type Reason) {
                            if (Reason==ETextCommit::OnEnter) {
                                if (Search.GetResults().Num()>0) Choose(0);
                                else Submit();
                            }
                        })
                    ]
                    +SHorizontalBox::Slot().AutoWidth().Padding(3,0,0,0)[
                        SNew(SBox).WidthOverride(32)
                        .Visibility_Lambda([this] { return Entry.IsValid() && !Entry->GetText().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })[
                            SNew(SButton).HAlign(HAlign_Center).VAlign(VAlign_Center).ButtonStyle(&ButtonStyle)
                            .NormalPaddingOverride(FMargin(0)).PressedPaddingOverride(FMargin(0))
                            .ContentPadding(2).ToolTipText(HideSearchText() ? FText::GetEmpty() : FText::FromString(TEXT("入力を消去")))
                            .ClickMethod(EButtonClickMethod::MouseDown)
                            .OnClicked_Lambda([this] {
                                Entry->SetText(FText::GetEmpty());
                                FocusEntry();
                                return FReply::Handled();
                            })[ SNew(SSearchMark).Mark(ESearchMark::Clear).Color(SearchText) ]
                        ]
                    ]
                    +SHorizontalBox::Slot().AutoWidth().Padding(4,0,0,0)[
                        SNew(SBox).WidthOverride(48)[
                            SNew(SButton).HAlign(HAlign_Center).VAlign(VAlign_Center)
                            .NormalPaddingOverride(FMargin(0)).PressedPaddingOverride(FMargin(0))
                            .ButtonStyle(&ButtonStyle).ClickMethod(EButtonClickMethod::MouseDown)
                            .ContentPadding(3).ToolTipText(HideSearchText() ? FText::GetEmpty() : FText::FromString(TEXT("検索  (Enter)")))
                            .OnClicked_Lambda([this]() { Submit(); return FReply::Handled(); })[
                                SNew(SSearchMark).Mark(ESearchMark::Search)
                            ]
                        ]
                    ]
                ]
            ]
        ]
        +SVerticalBox::Slot().AutoHeight()[
            SAssignNew(Results,SVerticalBox)
        ];

    // Match the HUD's centered 1280 x 720 letterbox in Slate's local units, including desktop DPI scaling.
    ChildSlot[
        SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
        .HAlign(HAlign_Center).VAlign(VAlign_Center).Visibility(EVisibility::SelfHitTestInvisible)[
            SNew(SBox).WidthOverride(1280).HeightOverride(720).Visibility(EVisibility::SelfHitTestInvisible)[
                SNew(SConstraintCanvas).Visibility(EVisibility::SelfHitTestInvisible)
                +SConstraintCanvas::Slot().Offset(FMargin(814,42,0,0)).Alignment(FVector2D::ZeroVector).AutoSize(true)[
                    SNew(SBox).WidthOverride(422)[Controls]
                ]
            ]
        ]
    ];
}

void SPinSearchWidget::FocusEntry() {
    FSlateApplication::Get().SetKeyboardFocus(Entry,EFocusCause::SetDirectly);
    Entry->SelectAllText();
}

bool SPinSearchWidget::Dismiss() {
    const bool Focused=HasAnyUserFocusOrFocusedDescendants();
    const bool WasOpen=Focused || Search.GetState()!=pinmap::EPlaceSearchState::Idle;
    if (Focused) FSlateApplication::Get().SetUserFocusToGameViewport(0);
    Search.Cancel();
    Refresh();
    return WasOpen;
}

void SPinSearchWidget::Submit() {
    Search.Submit(Entry->GetText().ToString());
    // Two local coordinate queries in a row can both complete synchronously.
    ShownState=pinmap::EPlaceSearchState::Idle;
    Refresh();
}

FReply SPinSearchWidget::Choose(int32 Index) {
    if (Search.GetResults().IsValidIndex(Index)) {
        const auto& Place=Search.GetResults()[Index];
        OnPlacePicked.ExecuteIfBound(Place.Latitude,Place.Longitude);
        Dismiss();
        if (auto Viewport=FSlateApplication::Get().GetGameViewport()) {
            return FReply::Handled().SetUserFocus(Viewport.ToSharedRef(),EFocusCause::SetDirectly);
        }
    }
    return FReply::Handled();
}

FReply SPinSearchWidget::OnPreviewKeyDown(const FGeometry& Geometry,const FKeyEvent& Event) {
    if (Event.GetKey()==EKeys::Escape) {
        Dismiss();
        return FReply::Handled();
    }
    if (Event.IsControlDown() && Event.GetKey()==EKeys::F) {
        FocusEntry();
        return FReply::Handled();
    }
    if (ResultButtons.Num()>0 && (Event.GetKey()==EKeys::Up || Event.GetKey()==EKeys::Down)) {
        const int32 Current=ResultButtons.IndexOfByPredicate([](const auto& Button) { return Button->HasKeyboardFocus(); });
        const bool Down=Event.GetKey()==EKeys::Down;
        const int32 Next=Current==INDEX_NONE ? (Down ? 0 : ResultButtons.Num()-1)
            : FMath::Clamp(Current+(Down ? 1 : -1),0,ResultButtons.Num()-1);
        return FReply::Handled().SetUserFocus(ResultButtons[Next].ToSharedRef(),EFocusCause::Navigation);
    }
    return SCompoundWidget::OnPreviewKeyDown(Geometry,Event);
}

void SPinSearchWidget::Refresh() {
    using pinmap::EPlaceSearchState;
    const auto State=Search.GetState();
    if (ShownState==State) return;
    ShownState=State;
    OnSearchFeedback.ExecuteIfBound(State);
    DrawResults(State,Search.GetResults(),Search.GetMessage());
}

void SPinSearchWidget::DrawResults(pinmap::EPlaceSearchState State,const TArray<pinmap::FPlaceResult>& Places,const FString& Message) {
    using pinmap::EPlaceSearchState;
    ResultButtons.Reset();
    Results->ClearChildren();
    if (State==EPlaceSearchState::Idle) return;

    auto Rows=SNew(SVerticalBox);
    static const FSlateRoundedBoxBrush ResultsBrush(SearchPanel,12.f,SearchBorder,2.8f);
    Results->AddSlot().AutoHeight().Padding(0,4,0,0)[
        SNew(SBorder).BorderImage(&ResultsBrush)
        .Padding(5)[Rows]
    ];
    const bool Loading=State==EPlaceSearchState::Loading;
    const bool Warning=State==EPlaceSearchState::Invalid || State==EPlaceSearchState::Failed;
    ESearchMark mark=ESearchMark::Pin;
    if (State==EPlaceSearchState::Invalid) mark=ESearchMark::Invalid;
    else if (State==EPlaceSearchState::Failed) mark=ESearchMark::Disconnected;
    else if (State==EPlaceSearchState::Empty) mark=ESearchMark::Empty;
    TSharedRef<SWidget> stateMark=Loading
        ? StaticCastSharedRef<SWidget>(SNew(SCircularThrobber).Radius(9).NumPieces(8))
        : StaticCastSharedRef<SWidget>(SNew(SSearchMark).Mark(mark).Color(Warning ? SearchWarning : SearchAccent));
    if (!Message.IsEmpty()) {
        Rows->AddSlot().AutoHeight().Padding(7,3,7,5)[
            SNew(SHorizontalBox)
            +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(22).HeightOverride(22)[stateMark]]
            +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(9,0)[
                SNew(STextBlock).Text(FText::FromString(Message)).Font(Font)
                    .ColorAndOpacity(SearchTextColor(Warning ? SearchWarning : SearchText)).AutoWrapText(true)
            ]
        ];
    }
    for (int32 i=0;i<Places.Num();++i) {
        const FText Label=FText::FromString(Places[i].Label);
        auto Button=SNew(SButton).HAlign(HAlign_Fill).VAlign(VAlign_Center)
            .ButtonStyle(&ButtonStyle).ClickMethod(EButtonClickMethod::MouseDown).ContentPadding(FMargin(8,2))
            .ToolTipText(HideSearchText() ? FText::GetEmpty() : Label).OnClicked(this,&SPinSearchWidget::Choose,i)[
                SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SSearchMark).Mark(ESearchMark::Pin)]
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3,0,10,0)[
                    SNew(STextBlock).Text(FText::AsNumber(i+1)).Font(Font).ColorAndOpacity(SearchTextColor(SearchAccent))]
                +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[
                    SNew(STextBlock).Text(Label).Font(Font).ColorAndOpacity(SearchTextColor(SearchText)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SSearchMark).Mark(ESearchMark::Next)]
            ];
        ResultButtons.Add(Button);
        Rows->AddSlot().AutoHeight().Padding(0,0,0,2)[SNew(SBox).HeightOverride(38)[Button]];
    }
    if (!Places.IsEmpty() && Places[0].Source!=pinmap::EPlaceSource::Coordinates) {
        const bool Gsi=Places[0].Source==pinmap::EPlaceSource::Gsi;
        auto CreditFont=Font;
        CreditFont.Size=11;
        Rows->AddSlot().AutoHeight().Padding(8,2)[
            SNew(STextBlock).Font(CreditFont).ColorAndOpacity(SearchTextColor(SearchAccent))
            .AutoWrapText(true).Text(FText::FromString(Gsi ? TEXT("国土地理院") : TEXT("Photon / © OpenStreetMap contributors")))
        ];
    }
}
