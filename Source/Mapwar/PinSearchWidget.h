#pragma once

#include "PinPlaceSearch.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;
class SVerticalBox;

class SPinSearchWidget : public SCompoundWidget {
public:
    DECLARE_DELEGATE_TwoParams(FOnPlacePicked, double, double);
    DECLARE_DELEGATE_OneParam(FOnSearchFeedback,pinmap::EPlaceSearchState);
    SLATE_BEGIN_ARGS(SPinSearchWidget) {}
        SLATE_EVENT(FOnPlacePicked, OnPlacePicked)
        SLATE_EVENT(FOnSearchFeedback, OnSearchFeedback)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    void FocusEntry();
    bool Dismiss();
    void Refresh();
    virtual FReply OnPreviewKeyDown(const FGeometry& Geometry,const FKeyEvent& Event) override;

private:
    friend class FReviewPinMap;
    pinmap::FPlaceSearch Search;
    pinmap::EPlaceSearchState ShownState=pinmap::EPlaceSearchState::Idle;
    FOnPlacePicked OnPlacePicked;
    FOnSearchFeedback OnSearchFeedback;
    TSharedPtr<SEditableTextBox> Entry;
    TSharedPtr<SVerticalBox> Results;
    TArray<TSharedPtr<SWidget>> ResultButtons;
    FSlateFontInfo Font;
    FEditableTextBoxStyle EntryStyle;
    FButtonStyle ButtonStyle;

    void Submit();
    void DrawResults(pinmap::EPlaceSearchState State,const TArray<pinmap::FPlaceResult>& Places,const FString& Message);
    FReply Choose(int32 Index);
};
