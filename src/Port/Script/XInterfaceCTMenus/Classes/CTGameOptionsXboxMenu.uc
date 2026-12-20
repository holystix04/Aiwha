// adds the port's frames ahead setting to the game options menu, under the game's own options. it applies as soon as
// it changes and is hidden where the backend has none.
extend class CTGameOptionsXboxMenu;

var() MenuText FramesAheadLabel;
var() MenuButtonEnum FramesAheadOption;
var() MenuButtonSprite FramesAheadLeftArrow;
var() MenuButtonSprite FramesAheadRightArrow;

// called from Init (the class has none of its own, and an extended class can only add functions): the row shows the
// saved value, or goes away
simulated function UpdateGamePadIndex()
{
    super.UpdateGamePadIndex();
    if (ConsoleCommand("PORTVIDEO FRAMESAHEAD") != "1")
    {
        FramesAheadLabel.bHidden = 1;
        FramesAheadOption.bHidden = 1;
        FramesAheadOption.bDisabled = 1;
        FramesAheadOption.Blurred.bHidden = 1;
        FramesAheadOption.BackgroundBlurred.bHidden = 1;
        FramesAheadLeftArrow.bHidden = 1;
        FramesAheadLeftArrow.bDisabled = 1;
        FramesAheadLeftArrow.Blurred.bHidden = 1;
        FramesAheadRightArrow.bHidden = 1;
        FramesAheadRightArrow.bDisabled = 1;
        FramesAheadRightArrow.Blurred.bHidden = 1;
        return;
    }
    if (ConsoleCommand("PORTVIDEO GET FramesAhead") == "1")
        FramesAheadOption.Current = 0;
    else
        FramesAheadOption.Current = 1;
}

simulated function FramesAheadChange()
{
    FramesAheadOption.Current = 1 - FramesAheadOption.Current;
    if (FramesAheadOption.Current == 0)
        ConsoleCommand("PORTVIDEO SET FramesAhead 1");
    else
        ConsoleCommand("PORTVIDEO SET FramesAhead 2");
}

defaultproperties
{
    FramesAheadLabel=(MenuFont=Font'OrbitFonts.OrbitBold15',Text="FRAMES AHEAD",DrawPivot=DP_MiddleMiddle,PosX=0.2875,PosY=0.608333,ScaleX=1,ScaleY=1,Pass=2,Style="LabelText")
    FramesAheadOption=(Items=("1 (LOW LAG)","2 (FASTER)"),Current=1,Blurred=(PosX=0.7125,PosY=0.608333),BackgroundBlurred=(PosX=0.7125,PosY=0.608333,ScaleX=0.32,ScaleY=0.04333),OnLeft="FramesAheadChange",OnRight="FramesAheadChange",Pass=2,Style="ButtonEnumStyle1")
    FramesAheadLeftArrow=(Blurred=(WidgetTexture=Texture'GUIContent.Menu.CT_ArrowLeft',DrawColor=(B=255,G=255,R=255,A=255),DrawPivot=DP_MiddleMiddle,PosX=0.52875,PosY=0.608333,ScaleX=0.75,ScaleY=0.75),Focused=(DrawColor=(B=255,G=255,R=255,A=255),ScaleX=0.9,ScaleY=0.9),bIgnoreController=1,OnSelect="FramesAheadChange",Pass=2)
    FramesAheadRightArrow=(Blurred=(WidgetTexture=Texture'GUIContent.Menu.CT_ArrowRight',DrawColor=(B=255,G=255,R=255,A=255),DrawPivot=DP_MiddleMiddle,PosX=0.8975,PosY=0.608333,ScaleX=0.75,ScaleY=0.75),Focused=(DrawColor=(B=255,G=255,R=255,A=255),ScaleX=0.9,ScaleY=0.9),bIgnoreController=1,OnSelect="FramesAheadChange",Pass=2)
}
