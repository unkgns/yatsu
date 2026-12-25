using System;
using System.Collections.Generic;
using System.Reflection;
using System.Reflection.Emit;
using System.Runtime.CompilerServices;
using System.Threading;

Console.WriteLine("Hello from CoreCLR on Horizon!");
Console.WriteLine($"OS: {Environment.OSVersion}");
Console.WriteLine($"ProcessorCount: {Environment.ProcessorCount}");
Console.WriteLine($"WorkingSet: {Environment.WorkingSet}");

// exercise threads + GC
var t = new Thread(() => Console.WriteLine("thread works"));
t.Start();
t.Join();

var arrays = new byte[10][];
for (int i = 0; i < arrays.Length; i++) { arrays[i] = new byte[1024 * 1024]; Console.WriteLine($"alloc {i}"); }
Console.WriteLine("before GC.Collect");
GC.Collect();
Console.WriteLine("GC.Collect ok");
GC.WaitForPendingFinalizers();
Console.WriteLine("WaitForPendingFinalizers ok");

// exercise Reflection InvokeStub_*
static int AddPair(int a, int b) => a + b;
Func<int, int, int> addPair = AddPair;
MethodInfo addPairMethod = addPair.Method;
int invoked = (int)addPairMethod.Invoke(addPair.Target, new object[] { 19, 23 })!;
if (invoked != 42)
    throw new Exception($"Unexpected invoke result: {invoked}");
Console.WriteLine($"reflection invoke ok ({invoked})");

// exercise multi-page DynamicMethod HostCodeHeap + free-list coalescing
[MethodImpl(MethodImplOptions.NoInlining)]
static void ExerciseDynamicMethods()
{
    var delegates = new List<Func<int, int>>(64);
    for (int i = 0; i < 64; i++)
    {
        var dm = new DynamicMethod($"SmokeDM_{i}", typeof(int), new[] { typeof(int) }, typeof(object).Module, skipVisibility: true);
        var il = dm.GetILGenerator();
        il.Emit(OpCodes.Ldarg_0);
        for (int k = 0; k < 16; k++)
        {
            il.Emit(OpCodes.Ldc_I4, (i + k) & 7);
            il.Emit(OpCodes.Add);
        }
        il.Emit(OpCodes.Ret);
        var fn = (Func<int, int>)dm.CreateDelegate(typeof(Func<int, int>));
        int v = fn(i);
        if (v != i + 56)
            throw new Exception($"Unexpected DM result {v} (expected {i + 56})");
        delegates.Add(fn);
    }

    // Free alternating entries to exercise 3-way coalescing when GC collects DynamicMethods.
    for (int i = 0; i < delegates.Count; i += 2)
        delegates[i] = null!;
    GC.Collect();
    GC.WaitForPendingFinalizers();
    GC.Collect();

    for (int i = 0; i < 32; i++)
    {
        var dm = new DynamicMethod($"SmokeDM2_{i}", typeof(int), new[] { typeof(int) }, typeof(object).Module, skipVisibility: true);
        var il = dm.GetILGenerator();
        il.Emit(OpCodes.Ldarg_0);
        il.Emit(OpCodes.Ldc_I4, i + 1);
        il.Emit(OpCodes.Add);
        il.Emit(OpCodes.Ret);
        var fn = (Func<int, int>)dm.CreateDelegate(typeof(Func<int, int>));
        if (fn(10) != 10 + i + 1)
            throw new Exception("Unexpected DM2 result");
    }

    for (int i = 1; i < delegates.Count; i += 2)
    {
        int v = delegates[i](i);
        if (v != i + 56)
            throw new Exception($"Unexpected surviving DM_{i} result {v} (expected {i + 56})");
    }
    GC.KeepAlive(delegates);
}

ExerciseDynamicMethods();
GC.Collect();
GC.WaitForPendingFinalizers();
GC.Collect();
Console.WriteLine("dynamic methods ok");

Console.WriteLine($"Math: {Math.Sqrt(144)}");
Console.WriteLine("DONE");

if (args.Length > 0 && !string.IsNullOrEmpty(args[0]))
{
    System.IO.File.WriteAllText(args[0], "SUCCESS: CoreCLR ran HelloWorld\n");
}
