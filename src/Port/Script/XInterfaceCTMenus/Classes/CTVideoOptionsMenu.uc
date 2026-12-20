// the port's video options, laid out and behaving like the game's sound and graphics options. changes apply on
// accept. the port's client keeps the values and answers the PORTVIDEO console commands.
class CTVideoOptionsMenu extends MenuTemplateTitledBXA
    transient;

const NUM_OPTIONS = 5;
const RESOLUTION_OPTION = 2;
const ASPECT_OPTION = 1;

var() MenuText Label;
var() MenuText OptionLabels[5];
var() MenuButtonEnum Options[5];
var() MenuButtonSprite OptionLeftArrows[5];
var() MenuButtonSprite OptionRightArrows[5];
// the PORTVIDEO name of each option; restore defaults asks the client, since the defaults follow the host's screen
var() string OptionKeys[5];
var() int PreviousSettings[5];
var() string PreviousResolution;
var() string ApplySettingsConfirm;

simulated function Init(string Args)
{
    super.Init(Args);
    Refresh();
    HideAButton(1);
}

simulated function HandleInputBack()
{
    OnBButton();
}

simulated function bool HandleInputGamePad(string ButtonName)
{
    if (ButtonName ~= "A")
    {
        OnAButton();
        return true;
    }
    return super.HandleInputGamePad(ButtonName);
}

simulated function bool MenuClosed(Menu closingMenu)
{
    local MenuQuestionYesNo QuestionMenu;

    QuestionMenu = MenuQuestionYesNo(closingMenu);
    if (QuestionMenu != none)
    {
        if (QuestionMenu.bSelectedYes)
            Apply();
        CloseMenu();
        return true;
    }
    return false;
}

simulated function OnBButton()
{
    if (ChangedOptions())
        OverlayMenuClass("XInterface.MenuQuestionYesNo", MakeQuotedString(ApplySettingsConfirm));
    else
        CloseMenu();
}

simulated function OnAButton()
{
    if (AButtonIcon.bHidden != 1)
        Apply();
}

simulated function OnXButton()
{
    local int I;

    for (I = 0; I < NUM_OPTIONS; I++)
    {
        SelectValue(I, ConsoleCommand("PORTVIDEO DEFAULT" @ OptionKeys[I]));
        if (I == ASPECT_OPTION)
            UpdateResolutions();
    }
    UpdateAButton();
}

simulated function Apply()
{
    local int I;

    for (I = 0; I < NUM_OPTIONS; I++)
    {
        ConsoleCommand("PORTVIDEO SET" @ OptionKeys[I] @ Options[I].Items[Options[I].Current]);
        PreviousSettings[I] = Options[I].Current;
    }
    PreviousResolution = Options[RESOLUTION_OPTION].Items[Options[RESOLUTION_OPTION].Current];
    HideAButton(1);
}

simulated function bool ChangedOptions()
{
    local int I;

    for (I = 0; I < NUM_OPTIONS; I++)
    {
        if (PreviousSettings[I] != Options[I].Current)
            return true;
    }
    // the same place in another aspect's list is another resolution
    return PreviousResolution != Options[RESOLUTION_OPTION].Items[Options[RESOLUTION_OPTION].Current];
}

simulated function UpdateAButton()
{
    if (ChangedOptions())
        HideAButton(0);
    else
        HideAButton(1);
}

simulated function OnRight()
{
    local int I;

    for (I = 0; I < NUM_OPTIONS; I++)
    {
        if (Options[I].bHasFocus != 0 || OptionLeftArrows[I].bHasFocus != 0 || OptionRightArrows[I].bHasFocus != 0)
        {
            ChangeOption(I, 1);
            return;
        }
    }
}

simulated function OnLeft()
{
    local int I;

    for (I = 0; I < NUM_OPTIONS; I++)
    {
        if (Options[I].bHasFocus != 0 || OptionLeftArrows[I].bHasFocus != 0 || OptionRightArrows[I].bHasFocus != 0)
        {
            ChangeOption(I, -1);
            return;
        }
    }
}

simulated function ChangeOption(int I, int Delta)
{
    local int NewItem;

    NewItem = Options[I].Current + Delta;
    if (NewItem >= Options[I].Items.Length)
    {
        if (Options[I].bNoWrap == 0)
            NewItem = 0;
        else
            NewItem = Options[I].Items.Length - 1;
    }
    else if (NewItem < 0)
    {
        if (Options[I].bNoWrap == 0)
            NewItem = Options[I].Items.Length - 1;
        else
            NewItem = 0;
    }
    Options[I].Current = NewItem;
    if (I == ASPECT_OPTION)
        UpdateResolutions();
    UpdateAButton();
}

// picks the item that reads Value, leaving the choice alone when none does
simulated function SelectValue(int I, string Value)
{
    local int J;

    for (J = 0; J < Options[I].Items.Length; J++)
    {
        if (Options[I].Items[J] ~= Value)
        {
            Options[I].Current = J;
            return;
        }
    }
}

// the resolution list follows the aspect ratio. the client sends it as one comma separated line.
simulated function UpdateResolutions()
{
    local string List, Item, Selected;
    local int Pos;

    Selected = Options[RESOLUTION_OPTION].Items[Options[RESOLUTION_OPTION].Current];
    List = ConsoleCommand("PORTVIDEO RESOLUTIONS" @ Options[ASPECT_OPTION].Items[Options[ASPECT_OPTION].Current]);
    Options[RESOLUTION_OPTION].Items.Length = 0;
    while (List != "")
    {
        Pos = InStr(List, ",");
        if (Pos < 0)
        {
            Item = List;
            List = "";
        }
        else
        {
            Item = Left(List, Pos);
            List = Mid(List, Pos + 1);
        }
        Options[RESOLUTION_OPTION].Items[Options[RESOLUTION_OPTION].Items.Length] = Item;
    }
    Options[RESOLUTION_OPTION].Current = 0;
    SelectValue(RESOLUTION_OPTION, Selected);
}

simulated function Refresh()
{
    local int I;

    for (I = 0; I < NUM_OPTIONS; I++)
    {
        if (I == RESOLUTION_OPTION)
            UpdateResolutions();
        SelectValue(I, ConsoleCommand("PORTVIDEO GET" @ OptionKeys[I]));
        PreviousSettings[I] = Options[I].Current;
    }
    PreviousResolution = Options[RESOLUTION_OPTION].Items[Options[RESOLUTION_OPTION].Current];
}

defaultproperties
{
    Label=(MenuFont=Font'OrbitFonts.OrbitBold15',Text="VIDEO OPTIONS",DrawPivot=DP_MiddleMiddle,PosX=0.5,PosY=0.108333,ScaleX=1.75,ScaleY=1.75,Style="LabelText")
    OptionLabels[0]=(MenuFont=Font'OrbitFonts.OrbitBold15',Text="DISPLAY MODE",DrawPivot=DP_MiddleMiddle,PosX=0.2875,PosY=0.258333,ScaleX=1,ScaleY=1,Pass=2,Style="LabelText")
    OptionLabels[1]=(Text="ASPECT RATIO",PosY=0.33333)
    OptionLabels[2]=(Text="RESOLUTION",PosY=0.40833)
    OptionLabels[3]=(Text="FRAME RATE LIMIT",PosY=0.48333)
    OptionLabels[4]=(Text="VSYNC",PosY=0.55833)
    Options[0]=(Items=("WINDOWED","FULLSCREEN"),Blurred=(PosX=0.7125,PosY=0.258333),BackgroundBlurred=(PosX=0.7125,PosY=0.258333,ScaleX=0.32,ScaleY=0.04333),OnLeft="OnLeft",OnRight="OnRight",Pass=2,Style="ButtonEnumStyle1")
    Options[1]=(Items=("4:3","16:10","16:9","21:9"),Blurred=(PosY=0.33333),BackgroundBlurred=(PosY=0.33333))
    Options[2]=(Items=("640 X 480"),Blurred=(PosY=0.40833),BackgroundBlurred=(PosY=0.40833))
    Options[3]=(Items=("30","60","120","UNLIMITED"),Blurred=(PosY=0.48333),BackgroundBlurred=(PosY=0.48333))
    Options[4]=(Items=("OFF","ON"),Blurred=(PosY=0.55833),BackgroundBlurred=(PosY=0.55833))
    OptionLeftArrows[0]=(Blurred=(WidgetTexture=Texture'GUIContent.Menu.CT_ArrowLeft',DrawColor=(B=255,G=255,R=255,A=255),DrawPivot=DP_MiddleMiddle,PosX=0.52875,PosY=0.258333,ScaleX=0.75,ScaleY=0.75),Focused=(DrawColor=(B=255,G=255,R=255,A=255),ScaleX=0.9,ScaleY=0.9),bIgnoreController=1,OnSelect="OnLeft",Pass=2)
    OptionLeftArrows[1]=(Blurred=(PosX=0.52875,PosY=0.33333))
    OptionLeftArrows[2]=(Blurred=(PosX=0.52875,PosY=0.40833))
    OptionLeftArrows[3]=(Blurred=(PosX=0.52875,PosY=0.48333))
    OptionLeftArrows[4]=(Blurred=(PosX=0.52875,PosY=0.55833))
    OptionRightArrows[0]=(Blurred=(WidgetTexture=Texture'GUIContent.Menu.CT_ArrowRight',DrawColor=(B=255,G=255,R=255,A=255),DrawPivot=DP_MiddleMiddle,PosX=0.8975,PosY=0.258333,ScaleX=0.75,ScaleY=0.75),Focused=(DrawColor=(B=255,G=255,R=255,A=255),ScaleX=0.9,ScaleY=0.9),bIgnoreController=1,OnSelect="OnRight",Pass=2)
    OptionRightArrows[1]=(Blurred=(PosX=0.8975,PosY=0.33333))
    OptionRightArrows[2]=(Blurred=(PosX=0.8975,PosY=0.40833))
    OptionRightArrows[3]=(Blurred=(PosX=0.8975,PosY=0.48333))
    OptionRightArrows[4]=(Blurred=(PosX=0.8975,PosY=0.55833))
    OptionKeys[0]="DisplayMode"
    OptionKeys[1]="AspectRatio"
    OptionKeys[2]="Resolution"
    OptionKeys[3]="FrameLimit"
    OptionKeys[4]="VSync"
    ApplySettingsConfirm="APPLY SETTINGS?"
    XLabel=(Text=": RESTORE DEFAULTS")
    XButton=(Blurred=(Text="RESTORE DEFAULTS"))
    ALabel=(Text="ACCEPT :")
    AButton=(Blurred=(Text="ACCEPT"))
    Background=(bHidden=1)
}
