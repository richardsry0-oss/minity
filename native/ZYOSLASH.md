# ZyoSlash+  (Minity's own language)

Put scripts in `app/src/main/assets/` as `.zyo` files and load them from `game.txt`:

    load Data.zyo
    load Main.zyo

Comments start with `--`. Keywords are not case sensitive. Variable names are.

## Variables
    Call PlayerName = "Player"        -- Call = make a local variable
    Call Health = 100
    Call IsAlive = true
    Health = Health - 10              -- change it later without Call

## Objects
    Call B = CreateObject[Part]       -- Part (cube) or Sphere
    B.Name = "Block"
    B.Parent = World                  -- nothing shows until Parent = World
    Call Block = World:GameFindChild("Block")   -- nil if it isn't there

Object properties: `Name  Parent  X Y Z  SizeX SizeY SizeZ  Color  Rotation  Visible  Shape  Touching`
Object functions: `:Destroy()  :Clone()  :MoveTo(x,y,z)  :SetSize(x,y,z)`
Colors are names (`"red"`) or hex (`"#ff8800"`).

## Player
Properties: `X Y Z  Speed  JumpPower  Color  Model` (Model = "Capsule", "Block" or "Egg")
Functions: `Player:Teleport(x,y,z)  Player:Respawn()  Player:Bounce(power)`

## Game functions
    GameGetFunction:LoopOne    -- runs once when PLAY starts
        ...
    End
    GameGetFunction:Loop       -- runs every frame (DeltaTime, Time are ready to use)
        ...
    End
    GameGetFunction:Touched    -- runs when the player touches a block. Hit = that block
        ...
    End
    GameGetFunction:Anything   -- your own function
        ...
    End

`CallFunction Anything` runs one of your functions once. `CallFunction Print("hi")` runs a built-in.

## ControlTablescript
A script whose first line is `ControlTablescript` only holds shared data. Any script reads and
writes that table with:

    GetTable = ControlTablescript
    Print(GetTable.Greeting)
    GetTable.Score = 5

## Logic
    If Health <= 0 Then ... ElseIf ... Then ... Else ... End
    Repeat 5 ... End
    Return
Operators: `+ - * / %`  `..` (join text)  `== ~= < > <= >=`  `And Or Not`

## Built-in functions
`Print(...)` `Message(...)` show text on screen. `Random(a,b)` `RandomInt(a,b)` `Sin(deg)` `Cos(deg)`
`Abs` `Floor` `Ceil` `Round` `Sqrt` `Min` `Max` `Clamp(x,lo,hi)` `ToString` `ToNumber` `Distance(a,b)`
Globals: `Time` `DeltaTime` `PI` `Hit` `World` `Player` `ControlTablescript`

Mistakes show on screen as `ZYO file line N` with what is wrong.
