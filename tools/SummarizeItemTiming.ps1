[CmdletBinding()]
param(
    [Parameter(Mandatory, ValueFromPipelineByPropertyName)]
    [Alias('FullName')]
    [string[]] $Path
)

begin { $samples = @{} }
process {
    foreach ($file in $Path) {
        foreach ($row in Import-Csv -LiteralPath $file -Delimiter "`t" -ErrorAction Stop) {
            if (!$samples.ContainsKey($row.stage)) {
                $samples[$row.stage] = [System.Collections.Generic.List[double]]::new()
            }
            $samples[$row.stage].Add([double]::Parse($row.ms, [Globalization.CultureInfo]::InvariantCulture))
        }
    }
}
end {
    foreach ($stage in ($samples.Keys | Sort-Object)) {
        $times = $samples[$stage]
        $times.Sort()
        $mid = [int][Math]::Floor($times.Count / 2)
        $median = if ($times.Count % 2) { $times[$mid] } else { ($times[$mid - 1] + $times[$mid]) / 2 }
        $p95 = [int][Math]::Ceiling(0.95 * $times.Count) - 1
        [pscustomobject]@{
            Stage = $stage
            Count = $times.Count
            MedianMs = [Math]::Round($median, 3)
            P95Ms = [Math]::Round($times[$p95], 3)
        }
    }
}
