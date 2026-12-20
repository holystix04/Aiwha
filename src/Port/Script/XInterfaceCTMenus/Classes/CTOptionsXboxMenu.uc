// adds the port's video options to the game's options menu, between sound / graphics and controller options
extend class CTOptionsXboxMenu;

var() MenuButtonText VideoOptions;

simulated function VideoOptionsSelected()
{
    CallMenuClass("XInterfaceCTMenus.CTVideoOptionsMenu");
}

// called from Init; a port without video options (the vita) hides the button and puts the others back at the xbox's spots
simulated function UpdateGamePadIndex()
{
    super.UpdateGamePadIndex();
    if (ConsoleCommand("PORTVIDEO AVAILABLE") != "0")
        return;
    VideoOptions.bHidden = 1;
    VideoOptions.bDisabled = 1;
    VideoOptions.Blurred.bHidden = 1;
    VideoOptions.BackgroundBlurred.bHidden = 1;
    Options[1].Blurred.PosY = 0.45;
    Options[1].BackgroundBlurred.PosY = 0.45;
    Options[2].Blurred.PosY = 0.55;
    Options[2].BackgroundBlurred.PosY = 0.55;
    Options[3].Blurred.PosY = 0.65;
    Options[3].BackgroundBlurred.PosY = 0.65;
}

defaultproperties
{
    Options[1]=(Blurred=(PosY=0.43),BackgroundBlurred=(PosY=0.43))
    Options[2]=(Blurred=(PosY=0.51),BackgroundBlurred=(PosY=0.51))
    Options[3]=(Blurred=(PosY=0.67),BackgroundBlurred=(PosY=0.67))
    VideoOptions=(Blurred=(Text="VIDEO OPTIONS",PosX=0.5,PosY=0.59),BackgroundBlurred=(PosX=0.5,PosY=0.59,ScaleX=0.6125,ScaleY=0.04333),OnSelect="VideoOptionsSelected",Style="ButtonTextStyle1")
}
