-- The host supplies only Roblox datatypes, a private document, a text compiler
-- and a bounded logger. Scripts get their own environment and a shared scheduler.
return function(rawGame, types, compile, report, isInstance, play)
    local now = 0
    local tasks, signals, tweens = {}, {}, {}
    local objects, handles = {}, {}
    local modules, loading, cancelled = {}, {}, {}
    local wrap, scriptFunction
    local api = {
        assert=assert, error=error, ipairs=ipairs, next=next, pairs=pairs, pcall=pcall,
        select=select, tonumber=tonumber, tostring=tostring, type=type, unpack=unpack,
        xpcall=xpcall, setmetatable=setmetatable, getmetatable=getmetatable,
        rawequal=rawequal, rawget=rawget, rawset=rawset, math=math, string=string,
        table=table, buffer=buffer, bit32=bit32, utf8=utf8, coroutine=coroutine,
        os=table.freeze({clock=function() return now end, time=os.time, date=os.date, difftime=os.difftime}),
        time=function() return now end, tick=function() return now end,
        _VERSION=_VERSION, _G={}, shared={},
    }
    for k,v in types do api[k]=v end
    api.typeof = function(v)
        if handles[v] then return "Instance" end
        return typeof(v)
    end
    local function log(kind, ...)
        local args = table.pack(...)
        local words = {}
        for i=1,args.n do words[i]=tostring(args[i]) end
        report(kind, table.concat(words, "\t"))
    end
    api.print=function(...) log("info",...) end
    api.warn=function(...) log("warn",...) end

    local function resume(thread, ...)
        if cancelled[thread] or coroutine.status(thread)=="dead" then return end
        local ok,reason,timeout = coroutine.resume(thread, ...)
        if not ok then
            report("error", debug.traceback(thread,tostring(reason)))
        elseif reason=="__wait" and coroutine.status(thread)=="suspended" then
            table.insert(tasks, {thread=thread, start=now, due=now+(timeout or 0)})
        end
    end
    local function makeThread(fn)
        if type(fn)=="thread" then return fn end
        return coroutine.create(fn)
    end
    local task = {}
    function task.wait(seconds)
        return coroutine.yield("__wait", math.max(0, seconds or 0))
    end
    function task.spawn(fn, ...)
        local thread=makeThread(fn)
        resume(thread, ...)
        return thread
    end
    function task.delay(seconds,fn,...)
        local thread=makeThread(fn)
        table.insert(tasks,{thread=thread,due=now+seconds,args=table.pack(...)})
        return thread
    end
    function task.defer(fn,...) return task.delay(0,fn,...) end
    function task.cancel(thread) cancelled[thread]=true end
    api.task=table.freeze(task)
    api.wait,api.spawn,api.delay=task.wait,task.spawn,task.delay

    local function signal()
        local callbacks={}
        local sig={}
        function sig:Connect(fn)
            assert(type(fn)=="function","Connect expects a function")
            local con={Connected=true}
            function con:Disconnect()
                self.Connected=false
                callbacks[self]=nil
            end
            callbacks[con]=fn
            return con
        end
        sig.connect=sig.Connect
        function sig:Once(fn)
            local con
            con=self:Connect(function(...)
                con:Disconnect()
                fn(...)
            end)
            return con
        end
        function sig:Wait()
            local co=coroutine.running()
            self:Once(function(...) resume(co, ...) end)
            return coroutine.yield()
        end
        local function fire(...)
            for con,fn in table.clone(callbacks) do
                if con.Connected then task.spawn(fn, ...) end
            end
        end
        return {public=table.freeze(sig),fire=fire}
    end
    local function event(obj,key)
        if not signals[obj] then signals[obj]={} end
        if not signals[obj][key] then signals[obj][key]=signal() end
        return signals[obj][key]
    end
    local function fire(obj,key,...)
        if signals[obj] and signals[obj][key] then signals[obj][key].fire(...) end
    end
    local eventNames={}
    for _,key in {"Changed","ChildAdded","ChildRemoved","AncestryChanged","Destroying","Touched",
        "TouchEnded","Heartbeat","Stepped","PreSimulation","PostSimulation","RenderStepped",
        "PlayerAdded","PlayerRemoving","CharacterAdded","CharacterRemoving","MouseClick","Triggered",
        "Activated","MouseButton1Click","InputBegan","InputEnded","Event","Died","HealthChanged",
        "OnServerEvent","OnClientEvent","AttributeChanged"} do
        eventNames[key]=true
    end

    local methods,proxyMeta={}, {__metatable="Instance"}
    local function unwrap(v) return handles[v] or v end
    local function many(list)
        local out={}
        for i,v in list do out[i]=wrap(v) end
        return out
    end
    wrap=function(obj)
        if obj==nil then return nil end
        if objects[obj] then return objects[obj] end
        local self=setmetatable({},proxyMeta)
        objects[obj],handles[self]=self,obj
        return self
    end
    function proxyMeta:__tostring() return tostring(handles[self]) end
    local player,character,root,humanoid
    local function child(obj,name)
        return wrap(handles[obj]:FindFirstChild(name))
    end
    function proxyMeta:__index(key)
        local raw=handles[self]
        if methods[key] then return methods[key] end
        if eventNames[key] then return event(self,key).public end
        if key=="Position" and raw:IsA("BasePart") then return raw.CFrame.Position end
        if key=="Orientation" and raw:IsA("BasePart") then
            local x,y,z=raw.CFrame:ToOrientation()
            return types.Vector3.new(math.deg(x),math.deg(y),math.deg(z))
        end
        if key=="AssemblyLinearVelocity" or key=="Velocity" then
            local ok,value=pcall(function() return raw.Velocity end)
            return if ok and value then value else types.Vector3.new(0,0,0)
        end
        if key=="Enabled" and raw:IsA("BaseScript") then return not raw.Disabled end
        if key=="Character" and self==player then return character end
        if key=="LocalPlayer" and raw.ClassName=="Players" then return player end
        if key=="Character" and raw.ClassName=="Player" then return character end
        if key=="UserId" and self==player then return 1 end
        if key=="RootPart" and self==humanoid then return root end
        local v=raw[key]
        if isInstance(v) then return wrap(v) end
        if type(v)=="function" then return nil end
        return v
    end
    function proxyMeta:__newindex(key,value)
        local raw=handles[self]
        if key=="Parent" then
            assert(self~=api.game and self~=value and (not value or not value:IsDescendantOf(self)),"invalid Parent")
            local old=self.Parent
            if old==value then return end
            raw.Parent=unwrap(value)
            if old then fire(old,"ChildRemoved",self) end
            if value then fire(value,"ChildAdded",self) end
            fire(self,"AncestryChanged",self,value)
        elseif key=="Position" and raw:IsA("BasePart") then
            raw.CFrame=(raw.CFrame - raw.CFrame.Position) + value
        elseif key=="Orientation" and raw:IsA("BasePart") then
            raw.CFrame=types.CFrame.new(raw.CFrame.Position)*types.CFrame.fromOrientation(math.rad(value.X),math.rad(value.Y),math.rad(value.Z))
        elseif key=="AssemblyLinearVelocity" then
            raw.Velocity=value
        elseif key=="Enabled" and raw:IsA("BaseScript") then
            raw.Disabled=not value
        else
            raw[key]=unwrap(value)
        end
        fire(self,"prop:"..key)
        if key=="Value" and raw:IsA("ValueBase") then fire(self,"Changed",value) else fire(self,"Changed",key) end
        if key=="Health" and raw:IsA("Humanoid") then
            fire(self,"HealthChanged",value)
            if value<=0 then fire(self,"Died") end
        end
    end
    for _,name in {"IsA","GetFullName","GetDebugId","GetAttribute","GetAttributes","HasTag","GetTags","AddTag","RemoveTag"} do
        methods[name]=function(self,...)
            local raw=handles[self]
            return raw[name](raw,...)
        end
    end
    for _,name in {"GetService","FindService","FindFirstChild","FindFirstChildOfClass","FindFirstChildWhichIsA",
        "FindFirstAncestor","FindFirstAncestorOfClass","FindFirstAncestorWhichIsA","Clone"} do
        methods[name]=function(self,...)
            local raw=handles[self]
            return wrap(raw[name](raw,...))
        end
    end
    function methods:GetChildren() return many(handles[self]:GetChildren()) end
    function methods:GetDescendants() return many(handles[self]:GetDescendants()) end
    function methods:IsDescendantOf(obj) return handles[self]:IsDescendantOf(handles[obj]) end
    function methods:IsAncestorOf(obj) return handles[self]:IsAncestorOf(handles[obj]) end
    function methods:Destroy()
        assert(self~=api.game and self~=api.workspace,"cannot destroy game or workspace")
        fire(self,"Destroying")
        self.Parent=nil
        handles[self]:Destroy()
        signals[self]=nil
    end
    methods.Remove=methods.Destroy
    function methods:ClearAllChildren()
        for _,v in self:GetChildren() do v:Destroy() end
    end
    function methods:SetAttribute(key,value)
        handles[self]:SetAttribute(key,value)
        fire(self,"attr:"..key)
        fire(self,"AttributeChanged",key)
    end
    function methods:GetAttributeChangedSignal(key) return event(self,"attr:"..key).public end
    function methods:GetPropertyChangedSignal(key) return event(self,"prop:"..key).public end
    function methods:WaitForChild(name,timeout)
        local start=now
        repeat
            local obj=child(self,name)
            if obj then return obj end
            task.wait()
        until timeout and now-start>=timeout
        return nil
    end
    function methods:GetPivot()
        if self:IsA("BasePart") then return self.CFrame end
        local primary=self.PrimaryPart or self:FindFirstChildWhichIsA("BasePart",true)
        return if primary then primary.CFrame else types.CFrame.new()
    end
    function methods:PivotTo(frame)
        if self:IsA("BasePart") then self.CFrame=frame return end
        local delta=frame * self:GetPivot():Inverse()
        for _,v in self:GetDescendants() do
            if v:IsA("BasePart") then v.CFrame=delta*v.CFrame end
        end
    end
    methods.SetPrimaryPartCFrame=methods.PivotTo
    methods.GetPrimaryPartCFrame=methods.GetPivot
    function methods:TranslateBy(delta) self:PivotTo(self:GetPivot()+delta) end
    function methods:MoveTo(pos) self:TranslateBy(pos-self:GetPivot().Position) end
    function methods:Fire(...) fire(self,"Event",...) end
    function methods:FireServer(...) fire(self,"OnServerEvent",player,...) end
    function methods:FireClient(_,...) fire(self,"OnClientEvent",...) end
    function methods:FireAllClients(...) fire(self,"OnClientEvent",...) end
    function methods:IsStudio() return true end
    function methods:IsRunning() return true end
    function methods:IsServer() return true end
    function methods:IsClient() return play end
    function methods:GetPlayers() return if player then {player} else {} end
    function methods:GetPlayerFromCharacter(model) return if model==character then player else nil end
    function methods:GetPlayerByUserId(id) return if id==1 then player else nil end
    function methods:TakeDamage(amount) self.Health=math.max(0,self.Health-amount) end
    function methods:AddItem(item,lifetime) task.delay(lifetime or 10,function() item:Destroy() end) end
    function methods:GetTagged(tag)
        local out={}
        for _,v in api.game:GetDescendants() do if v:HasTag(tag) then table.insert(out,v) end end
        return out
    end
    api.Instance=table.freeze({new=function(class,parent)
        local obj=wrap(types.Instance.new(class))
        if parent then obj.Parent=parent end
        return obj
    end})
    api.TweenInfo=table.freeze({new=function(duration,style,direction,count,reverses,delay)
        return {Time=duration or 1,EasingStyle=style,EasingDirection=direction,RepeatCount=count or 0,
            Reverses=reverses,DelayTime=delay or 0}
    end})
    function methods:Create(obj,info,goal)
        assert(self.ClassName=="TweenService","Create requires TweenService")
        local finished=signal()
        local tween={Completed=finished.public}
        function tween:Play()
            local initial={}
            for key in goal do initial[key]=obj[key] end
            local start=now+info.DelayTime
            tweens[self]=function()
                if now<start then return end
                local t=math.clamp((now-start)/math.max(info.Time,0.0001),0,1)
                for key,value in goal do
                    local a=initial[key]
                    if type(value)=="number" then obj[key]=a+(value-a)*t else obj[key]=a:Lerp(value,t) end
                end
                if t>=1 then
                    tweens[self]=nil
                    finished.fire(types.Enum.PlaybackState.Completed)
                end
            end
        end
        function tween:Cancel() tweens[self]=nil end
        return tween
    end

    api.game=wrap(rawGame)
    api.workspace=api.game:GetService("Workspace")
    api.Game,api.Workspace=api.game,api.workspace
    local run=api.game:GetService("RunService")
    local players=api.game:GetService("Players")
    local input=api.game:GetService("UserInputService")
    local keys={}
    function methods:IsKeyDown(key) return keys[key.Name] or false end

    scriptFunction=function(script)
        local env=setmetatable({script=script},{__index=api,__metatable="environment"})
        return compile(script.Source,script:GetFullName(),env)
    end
    function api.require(module)
        assert(handles[module] and module:IsA("ModuleScript"),"require expects a local ModuleScript")
        if modules[module]~=nil then return modules[module] end
        assert(not loading[module],"recursive module load")
        loading[module]=true
        local ok,result=pcall(function() return scriptFunction(module)() end)
        loading[module]=nil
        if not ok then error(result) end
        assert(result~=nil,"module must return a value")
        modules[module]=result
        return result
    end
    local function setupPlayer()
        local function new(class,name,parent)
            local obj=api.Instance.new(class)
            obj.Name=name
            obj.Parent=parent
            return obj
        end
        player=new("Player","Player1",players)
        character=new("Model","Player1",api.workspace)
        root=new("Part","HumanoidRootPart",character)
        root.Size=types.Vector3.new(2,5,1.5)
        root.Anchored=false
        root.CanCollide=true
        root.Transparency=1
        local spawn=api.workspace:FindFirstChildWhichIsA("SpawnLocation",true)
        root.CFrame=types.CFrame.new(if spawn then spawn.Position+types.Vector3.new(0,spawn.Size.Y/2+3,0) else types.Vector3.new(0,10,0))
        character.PrimaryPart=root
        humanoid=new("Humanoid","Humanoid",character)
        humanoid.Health=100
        humanoid.WalkSpeed=16
        humanoid.JumpPower=50
        new("Backpack","Backpack",player)
        local playerGui=new("PlayerGui","PlayerGui",player)
        local starter=api.game:FindService("StarterGui")
        if starter then for _,ui in starter:GetChildren() do ui:Clone().Parent=playerGui end end
    end
    local function start()
        if play then setupPlayer() end
        local scripts=api.game:GetService("ServerScriptService")
        for _,script in api.game:GetDescendants() do
            local server=script.ClassName=="Script" and (script:IsDescendantOf(scripts) or script:IsDescendantOf(api.workspace))
            local client=play and script.ClassName=="LocalScript" and
                (script:IsDescendantOf(player) or script:IsDescendantOf(character) or script:FindFirstAncestorOfClass("StarterPlayer") or script:FindFirstAncestorOfClass("ReplicatedFirst"))
            if (server or client) and not script.Disabled then
                local ok,fn=pcall(scriptFunction,script)
                if ok then task.spawn(fn) else report("error",tostring(fn)) end
            end
        end
        if player then
            fire(players,"PlayerAdded",player)
            fire(player,"CharacterAdded",character)
        end
        return root and handles[root]
    end
    local function step(dt)
        now+=dt
        local pending=tasks
        tasks={}
        for _,item in pending do
            if item.due>now then table.insert(tasks,item)
            elseif item.args then resume(item.thread, table.unpack(item.args,1,item.args.n))
            else resume(item.thread,now-item.start) end
        end
        for key,update in tweens do
            local ok,msg=pcall(update)
            if not ok then tweens[key]=nil report("error",tostring(msg)) end
        end
        fire(run,"Stepped",now,dt)
        fire(run,"PreSimulation",dt)
    end
    local function after(dt)
        fire(run,"PostSimulation",dt)
        fire(run,"Heartbeat",dt)
        if play then fire(run,"RenderStepped",dt) end
    end
    local function touch(a,b,began)
        a,b=wrap(a),wrap(b)
        local name=if began then "Touched" else "TouchEnded"
        fire(a,name,b)
        fire(b,name,a)
    end
    local function key(name,down)
        if keys[name]==down then return end
        keys[name]=down
        fire(input,if down then "InputBegan" else "InputEnded",
            {KeyCode=types.Enum.KeyCode[name],UserInputType=types.Enum.UserInputType.Keyboard},false)
    end
    local function click(raw)
        local obj=wrap(raw)
        if obj:IsA("GuiButton") then
            fire(obj,"Activated")
            fire(obj,"MouseButton1Click")
        else
            local detector=obj:FindFirstChildOfClass("ClickDetector")
            if detector then fire(detector,"MouseClick",player) end
        end
    end
    return {start=start,step=step,after=after,touch=touch,key=key,click=click}
end
